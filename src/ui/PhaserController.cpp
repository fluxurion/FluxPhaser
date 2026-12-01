#include "PhaserController.h"

#include "../core/ConditionMeta.h"
#include "../core/I18n.h"
#include "../core/PhaseValidator.h"
#include "../core/SqlGenerator.h"
#include "../core/SqlParser.h"
#include "../platform/WinPlatform.h"

#include <RmlUi/Core/Elements/ElementFormControl.h>
#include <SDL_keycode.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <map>
#include <sstream>

namespace phaser {

namespace {

int64_t ParseI64(const std::string& s, int64_t def = 0) {
    if (s.empty()) return def;
    try {
        size_t idx = 0;
        long long v = std::stoll(s, &idx, 0);
        return static_cast<int64_t>(v);
    } catch (...) {
        return def;
    }
}

uint32_t ParseU32(const std::string& s, uint32_t def = 0) {
    int64_t v = ParseI64(s, static_cast<int64_t>(def));
    return v < 0 ? def : static_cast<uint32_t>(v);
}

uint64_t ParseU64(const std::string& s, uint64_t def = 0) {
    if (s.empty()) return def;
    try {
        return static_cast<uint64_t>(std::stoull(s, nullptr, 0));
    } catch (...) {
        return def;
    }
}

std::string ToLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

uint64_t SpawnKey(const SpawnPhaseRow& s) {
    return (static_cast<uint64_t>(s.is_gameobject ? 1ULL : 0ULL) << 63) | (s.guid & 0x7FFFFFFFFFFFFFFFULL);
}

Rml::Element* FindAncestorWithAttr(Rml::Element* el, const Rml::String& attr, Rml::String& out_val) {
    while (el) {
        if (el->HasAttribute(attr)) {
            out_val = el->GetAttribute<Rml::String>(attr, "");
            return el;
        }
        el = el->GetParentNode();
    }
    return nullptr;
}

void AppendFlagsPills(std::ostringstream& os, uint8_t flags) {
    if (flags & PHASE_FLAG_OVERWRITE_EXISTING) {
        os << "<span class=\"badge badge-purple\">OVERWRITE</span>";
    }
    if (flags & PHASE_FLAG_NO_MORE_PHASES) {
        os << "<span class=\"badge badge-blue\">NO_MORE</span>";
    }
    if (flags & PHASE_FLAG_NEGATE_PHASE) {
        os << "<span class=\"badge badge-orange\">NEGATE</span>";
    }
    if (flags == 0) {
        os << "<span class=\"badge badge-cyan\">ADD</span>";
    }
}

} // namespace

void PhaserController::DomListener::ProcessEvent(Rml::Event& event) {
    if (!owner_) return;
    Rml::Element* target = event.GetTargetElement();
    if (!target) return;

    if (event.GetId() == Rml::EventId::Click) {
        owner_->HandleClick(target);
    } else if (event.GetId() == Rml::EventId::Change) {
        owner_->HandleChange(target, event);
    }
}

PhaserController::PhaserController(Rml::Context* context, std::string ui_root)
    : context_(context)
    , ui_root_(std::move(ui_root))
    , storage_(GetAppDataDir(), GetFluxSaiConfigPath()) {
    listener_ = std::make_unique<DomListener>(this);
}

PhaserController::~PhaserController() = default;

const std::string& PhaserController::T(const std::string& key) const {
    return Tr(settings_.lang, key);
}

bool PhaserController::Initialize() {
    settings_ = storage_.LoadSettings();
    recent_zones_ = storage_.LoadRecentZones();
    db_draft_ = settings_.db;

    std::string rml_path = ui_root_ + "/main.rml";
    doc_ = context_->LoadDocument(rml_path);
    if (!doc_) {
        std::cerr << "Failed to load RML document: " << rml_path << std::endl;
        return false;
    }

    ApplyThemeClass();
    BindEvents();
    doc_->Show();
    RenderAll();

    // Try auto-connect in background if user already has DB credentials (from FluxPhaser or imported from FluxSAI)
    if (settings_.has_saved_db) {
        StartConnectDb();
    }
    return true;
}

void PhaserController::BindEvents() {
    if (!doc_) return;
    Rml::Element* body = doc_->GetElementById("app-body");
    if (!body) return;
    body->AddEventListener(Rml::EventId::Click, listener_.get());
    body->AddEventListener(Rml::EventId::Change, listener_.get());
}

void PhaserController::ApplyThemeClass() {
    if (!doc_) return;
    Rml::Element* body = doc_->GetElementById("app-body");
    if (!body) return;
    body->SetClass("theme-light", settings_.theme == Theme::Light);
}

void PhaserController::ShowToast(const std::string& msg, const std::string& kind) {
    toast_msg_ = msg;
    toast_kind_ = kind;
    toast_ticks_left_ = 190; // ~3s at 60fps
    RenderToast();
}

void PhaserController::Tick() {
    if (toast_ticks_left_ > 0) {
        --toast_ticks_left_;
        if (toast_ticks_left_ == 0) {
            toast_msg_.clear();
            RenderToast();
        }
    }

    auto ready = [](auto& fut) {
        return fut.valid() && fut.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
    };

    if (pending_db_test_ && ready(fut_db_test_)) {
        auto r = fut_db_test_.get();
        pending_db_test_ = false;
        db_busy_ = false;
        db_modal_success_ = r.ok;
        db_modal_status_ = r.msg;
        if (active_modal_ == ActiveModal::Db) RenderModal();
    }

    if (pending_db_connect_ && ready(fut_db_connect_)) {
        auto r = fut_db_connect_.get();
        pending_db_connect_ = false;
        db_busy_ = false;
        db_connected_ = r.ok;
        if (r.ok) {
            settings_.db = db_draft_;
            settings_.has_saved_db = true;
            storage_.SaveSettings(settings_);
            if (active_modal_ == ActiveModal::Db) active_modal_ = ActiveModal::None;
            ShowToast(T("connected"), "success");
            StartFetchZoneOverview();
        } else {
            db_modal_success_ = false;
            db_modal_status_ = r.msg;
            if (active_modal_ == ActiveModal::Db) RenderModal();
        }
        RenderSidebar();
        RenderTopbar();
        RenderModal();
    }

    if (pending_overview_ && ready(fut_overview_)) {
        auto r = fut_overview_.get();
        pending_overview_ = false;
        if (r.ok) {
            db_zones_ = std::move(r.zones);
            RenderSidebar();
        }
    }

    if (pending_workspace_ && ready(fut_workspace_)) {
        auto r = fut_workspace_.get();
        pending_workspace_ = false;
        if (r.ok) {
            ws_ = std::move(r.ws);
            has_workspace_ = true;
            active_tab_ = ActiveTab::Phases;
            collapsed_phases_.clear();
            selected_spawn_keys_.clear();
            spawn_load_map_id_ = ws_.map_id > 0 ? std::to_string(ws_.map_id) : "";
            storage_.SaveRecentZone(ws_);
            recent_zones_ = storage_.LoadRecentZones();
            ShowToast("Loaded Zone " + std::to_string(ws_.zone_id), "success");
            RenderAll();
        } else {
            ShowToast("Load failed: " + r.err, "error");
        }
    }

    if (pending_spawns_ && ready(fut_spawns_)) {
        auto r = fut_spawns_.get();
        pending_spawns_ = false;
        if (r.ok) {
            ws_.map_id = r.map_id;
            ws_.spawns = std::move(r.spawns);
            selected_spawn_keys_.clear();
            ShowToast("Loaded " + std::to_string(ws_.spawns.size()) + " spawns on Map " + std::to_string(r.map_id), "success");
            RenderContent();
            RenderTopbar();
        } else {
            ShowToast("Spawn load failed: " + r.err, "error");
        }
    }

    if (pending_db_apply_ && ready(fut_db_apply_)) {
        auto r = fut_db_apply_.get();
        pending_db_apply_ = false;
        if (r.ok) {
            for (auto& s : ws_.spawns) {
                s.orig_phase_mask = s.phase_mask;
                s.orig_phase_id = s.phase_id;
            }
            storage_.SaveRecentZone(ws_);
            ShowToast("Saved Zone " + std::to_string(ws_.zone_id) + " to DB!", "success");
            StartFetchZoneOverview();
            RenderContent();
        } else {
            ShowToast("Save to DB failed: " + r.msg, "error");
        }
    }
}

bool PhaserController::HandleGlobalKey(int sdl_keycode, bool ctrl) {
    if (sdl_keycode == SDLK_ESCAPE) {
        if (cond_popup_open_) {
            cond_popup_open_ = false;
            RenderPopup();
            return true;
        }
        if (active_modal_ != ActiveModal::None) {
            active_modal_ = ActiveModal::None;
            RenderModal();
            return true;
        }
    }
    if (ctrl && sdl_keycode == SDLK_s && has_workspace_) {
        ExportSqlToFile();
        return true;
    }
    if (ctrl && sdl_keycode == SDLK_o) {
        ImportSqlFromFile();
        return true;
    }
    return false;
}

void PhaserController::RenderAll() {
    RenderSidebar();
    RenderTopbar();
    RenderContent();
    RenderModal();
    RenderPopup();
    RenderToast();
}

void PhaserController::RenderSidebar() {
    if (!doc_) return;
    Rml::Element* sb = doc_->GetElementById("sidebar");
    if (!sb) return;

    std::ostringstream os;
    os << "<div class=\"sidebar-header\">"
       << "<span class=\"logo-text\">FluxPhaser</span>"
       << "<div class=\"header-buttons\">"
       << "<button type=\"button\" class=\"icon-square-btn\" data-action=\"open-options\" title=\"" << EscapeXml(T("options")) << "\">*</button>"
       << "</div>"
       << "</div>";

    // Database connection card
    os << "<div class=\"sidebar-section\">"
       << "<div class=\"section-title\">" << EscapeXml(T("database")) << "</div>"
       << "<button type=\"button\" class=\"db-status-btn" << (db_connected_ ? " connected" : "") << "\" data-action=\"open-db\">"
       << "<span class=\"db-dot" << (db_connected_ ? " connected" : "") << "\"></span>"
       << "<span>" << EscapeXml(db_connected_ ? (settings_.db.database + " @ " + settings_.db.host) : T("disconnected")) << "</span>"
       << "</button>"
       << "</div>";

    // Load Zone / Map
    os << "<div class=\"sidebar-section\">"
       << "<div class=\"section-title\">" << EscapeXml(T("loadZoneMap")) << "</div>"
       << "<input type=\"text\" class=\"text sidebar-field\" data-input=\"sb-zone\" value=\"" << EscapeXml(sidebar_zone_input_) << "\" placeholder=\"" << EscapeXml(T("zoneId")) << "\" />"
       << "<input type=\"text\" class=\"text sidebar-field\" data-input=\"sb-map\" value=\"" << EscapeXml(sidebar_map_input_) << "\" placeholder=\"" << EscapeXml(T("mapIdOpt")) << "\" />"
       << "<button type=\"button\" class=\"btn-primary sidebar-btn\" data-action=\"sb-load-zone\">" << EscapeXml(T("loadZone")) << "</button>"
       << "<button type=\"button\" class=\"btn-ghost sidebar-btn\" data-action=\"open-new-zone\">" << EscapeXml(T("newZone")) << "</button>"
       << "</div>";

    // Zones in DB list
    os << "<div class=\"section-title\">" << EscapeXml(T("zonesInDb")) << " (" << db_zones_.size() << ")</div>"
       << "<input type=\"text\" class=\"text sidebar-field\" data-input=\"zone-filter\" value=\"" << EscapeXml(zone_filter_) << "\" placeholder=\"" << EscapeXml(T("filter")) << "\" />"
       << "<div class=\"zone-list-box\">";

    std::string flt = ToLower(zone_filter_);
    int shown = 0;
    for (const auto& z : db_zones_) {
        std::string zstr = std::to_string(z.zone_id);
        if (!flt.empty()) {
            std::string cstr = ToLower(z.sample_comment);
            if (zstr.find(flt) == std::string::npos && cstr.find(flt) == std::string::npos) continue;
        }
        bool active = has_workspace_ && ws_.zone_id == z.zone_id;
        os << "<div class=\"zone-list-item" << (active ? " active" : "") << "\" data-action=\"pick-db-zone\" data-zone=\"" << z.zone_id << "\">"
           << "<div style=\"display:flex;justify-content:space-between;\">"
           << "<span style=\"font-weight:bold;font-size:12dp;\">Zone " << z.zone_id << "</span>"
           << "<span class=\"badge badge-cyan\">" << z.phase_count << "</span>"
           << "</div>";
        if (!z.sample_comment.empty()) {
            os << "<span style=\"font-size:10dp;color:#8b949e;\">" << EscapeXml(z.sample_comment) << "</span>";
        }
        os << "</div>";
        if (++shown >= 180) break;
    }
    if (db_zones_.empty()) {
        os << "<div style=\"padding:8dp;font-size:11dp;color:#6e7681;text-align:center;\">"
           << EscapeXml(db_connected_ ? "No phase_definitions" : T("disconnected")) << "</div>";
    }
    os << "</div>";

    os << "<div class=\"sidebar-footer\">HeronCore Phasing Studio</div>";
    sb->SetInnerRML(os.str());
}

void PhaserController::RenderTopbar() {
    if (!doc_) return;
    Rml::Element* tb = doc_->GetElementById("topbar");
    if (!tb) return;

    std::ostringstream os;
    os << "<div class=\"topbar-left\">";
    if (has_workspace_) {
        auto issues = AuditWorkspace(ws_);
        size_t err_cnt = 0;
        for (const auto& it : issues) if (it.severity == "error" || it.severity == "warn") ++err_cnt;

        os << "<span class=\"badge badge-cyan\">Zone " << ws_.zone_id << "</span>";
        if (ws_.map_id > 0) {
            os << "<span class=\"badge badge-purple\">Map " << ws_.map_id << "</span>";
        }
        os << "<div class=\"segmented-toggle\">"
           << "<button type=\"button\" class=\"seg-btn" << (active_tab_ == ActiveTab::Phases ? " active" : "") << "\" data-action=\"tab\" data-tab=\"0\">"
           << EscapeXml(T("tabPhases")) << " (" << ws_.phase_defs.size() << ")</button>"
           << "<button type=\"button\" class=\"seg-btn" << (active_tab_ == ActiveTab::Terrain ? " active" : "") << "\" data-action=\"tab\" data-tab=\"1\">"
           << EscapeXml(T("tabTerrain")) << " (" << (ws_.terrain_defaults.size() + ws_.terrain_conds.size()) << ")</button>"
           << "<button type=\"button\" class=\"seg-btn" << (active_tab_ == ActiveTab::Spawns ? " active" : "") << "\" data-action=\"tab\" data-tab=\"2\">"
           << EscapeXml(T("tabSpawns")) << " (" << ws_.spawns.size() << ")</button>"
           << "<button type=\"button\" class=\"seg-btn" << (active_tab_ == ActiveTab::Audit ? " active" : "") << "\" data-action=\"tab\" data-tab=\"3\">"
           << EscapeXml(T("tabAudit")) << " (" << err_cnt << ")</button>"
           << "<button type=\"button\" class=\"seg-btn" << (active_tab_ == ActiveTab::Sql ? " active" : "") << "\" data-action=\"tab\" data-tab=\"4\">"
           << EscapeXml(T("tabSql")) << "</button>"
           << "</div>";
    } else {
        os << "<span style=\"font-weight:bold;color:#8b949e;\">HeronCore Phasing &amp; Conditions Tool</span>";
    }
    os << "</div>";

    os << "<div class=\"topbar-right\">"
       << "<button type=\"button\" class=\"btn-ghost\" data-action=\"open-import\">" << EscapeXml(T("import")) << "</button>";
    if (has_workspace_) {
        os << "<button type=\"button\" class=\"btn-green\" data-action=\"export-sql\">" << EscapeXml(T("export")) << "</button>";
        if (db_connected_) {
            os << "<button type=\"button\" class=\"btn-blue\" data-action=\"save-db\">" << EscapeXml(T("saveToDb")) << "</button>";
        }
        os << "<button type=\"button\" class=\"btn-ghost\" data-action=\"close-ws\">" << EscapeXml(T("clear")) << "</button>";
    }
    os << "</div>";

    tb->SetInnerRML(os.str());
}

void PhaserController::RenderContent() {
    if (!has_workspace_) {
        RenderWelcome();
        return;
    }
    switch (active_tab_) {
        case ActiveTab::Phases: RenderPhasesTab(); break;
        case ActiveTab::Terrain: RenderTerrainTab(); break;
        case ActiveTab::Spawns: RenderSpawnsTab(); break;
        case ActiveTab::Audit: RenderAuditTab(); break;
        case ActiveTab::Sql: RenderSqlTab(); break;
    }
}

void PhaserController::RenderWelcome() {
    if (!doc_) return;
    Rml::Element* body = doc_->GetElementById("content-body");
    if (!body) return;

    std::ostringstream os;
    os << "<div class=\"welcome-container\">"
       << "<div class=\"welcome-logo\">FluxPhaser</div>"
       << "<div class=\"welcome-title\">" << EscapeXml(T("welcomeTitle")) << "</div>"
       << "<div class=\"welcome-subtitle\">" << EscapeXml(T("welcomeText")) << "</div>";

    os << "<div class=\"glass-card welcome-box\">"
       << "<div class=\"row-flex\" style=\"justify-content:center;\">"
       << "<button type=\"button\" class=\"btn-primary\" data-action=\"open-db\">" << EscapeXml(T("database")) << "</button>"
       << "<button type=\"button\" class=\"btn-blue\" data-action=\"open-new-zone\">" << EscapeXml(T("newZone")) << "</button>"
       << "<button type=\"button\" class=\"btn-green\" data-action=\"open-import\">" << EscapeXml(T("import")) << "</button>"
       << "<button type=\"button\" class=\"btn-ghost\" data-action=\"load-sample-gilneas\">Sample: Gilneas (4714)</button>"
       << "</div>"
       << "</div>";

    os << "<div class=\"glass-card welcome-box\">"
       << "<div class=\"section-title\">" << EscapeXml(T("recentZones")) << "</div>";
    if (recent_zones_.empty()) {
        os << "<div style=\"color:#6e7681;padding:10dp 0;text-align:center;\">" << EscapeXml(T("noRecentZones")) << "</div>";
    } else {
        for (const auto& r : recent_zones_) {
            os << "<div class=\"recent-item\" data-action=\"open-recent\" data-zone=\"" << r.zone_id << "\" data-map=\"" << r.map_id << "\">"
               << "<div>"
               << "<span style=\"font-weight:bold;color:#39d0d8;\">Zone " << r.zone_id << "</span>"
               << (r.map_id > 0 ? (" <span class=\"badge badge-purple\">Map " + std::to_string(r.map_id) + "</span>") : "")
               << "<div style=\"font-size:11dp;color:#8b949e;\">" << EscapeXml(r.summary) << "</div>"
               << "</div>"
               << "<span class=\"badge badge-cyan\">" << r.phase_count << " phases / " << r.cond_count << " conds</span>"
               << "</div>";
        }
    }
    os << "</div></div>";
    body->SetInnerRML(os.str());
}

void PhaserController::RenderPhasesTab() {
    if (!doc_) return;
    Rml::Element* body = doc_->GetElementById("content-body");
    if (!body) return;

    std::ostringstream os;
    os << "<div class=\"glass-card toolbar-card\">"
       << "<div class=\"row-flex\">"
       << "<button type=\"button\" class=\"btn-primary\" data-action=\"add-phase\">+ " << EscapeXml(T("addPhase")) << "</button>"
       << "<button type=\"button\" class=\"btn-ghost\" data-action=\"renumber-phases\">" << EscapeXml(T("autoRenumber")) << "</button>"
       << "</div>"
       << "<div class=\"row-flex\">"
       << "<span class=\"badge badge-cyan\">Phases: " << ws_.phase_defs.size() << "</span>"
       << "<span class=\"badge badge-blue\">Conds(23): " << ws_.phase_conds.size() << "</span>"
       << "<span class=\"badge badge-purple\">phase_area: " << ws_.phase_areas.size() << "</span>"
       << "</div></div>";

    for (size_t pi = 0; pi < ws_.phase_defs.size(); ++pi) {
        const auto& p = ws_.phase_defs[pi];
        bool collapsed = collapsed_phases_.count(p.entry) > 0;
        std::string pid_label = p.phase_id.empty() ? ("Mask " + std::to_string(p.phasemask)) : ("PhaseId: " + p.phase_id);
        std::string preset_val = preset_num_inputs_.count(p.entry) ? preset_num_inputs_[p.entry] : "";

        // Collect conditions matching this phase entry
        std::map<uint32_t, std::vector<size_t>> else_groups;
        for (size_t ci = 0; ci < ws_.phase_conds.size(); ++ci) {
            if (ws_.phase_conds[ci].source_entry == static_cast<int32_t>(p.entry)) {
                else_groups[ws_.phase_conds[ci].else_group].push_back(ci);
            }
        }
        size_t total_conds = 0;
        for (const auto& kv : else_groups) total_conds += kv.second.size();

        os << "<div class=\"glass-phase phase-card\">"
           << "<div class=\"phase-header\" data-action=\"toggle-phase\" data-entry=\"" << p.entry << "\">"
           << "<div class=\"row-flex\">"
           << "<span style=\"font-weight:bold;color:#39d0d8;\">" << (collapsed ? "[+]" : "[-]") << " Entry #" << p.entry << "</span>"
           << "<span class=\"badge badge-green\">" << EscapeXml(pid_label) << "</span>";
        AppendFlagsPills(os, p.flags);
        os << "<span class=\"badge badge-blue\">" << total_conds << " conds</span>"
           << "<span style=\"color:#8b949e;font-size:12dp;\">" << EscapeXml(p.comment) << "</span>"
           << "</div>"
           << "<div class=\"row-flex\">"
           << "<button type=\"button\" class=\"hdr-icon-btn\" data-action=\"move-phase\" data-pidx=\"" << pi << "\" data-dir=\"-1\" title=\"Up\">Up</button>"
           << "<button type=\"button\" class=\"hdr-icon-btn\" data-action=\"move-phase\" data-pidx=\"" << pi << "\" data-dir=\"1\" title=\"Down\">Dn</button>"
           << "<button type=\"button\" class=\"hdr-icon-btn\" data-action=\"dup-phase\" data-pidx=\"" << pi << "\" title=\"Duplicate\">Dup</button>"
           << "<button type=\"button\" class=\"hdr-icon-btn danger\" data-action=\"del-phase\" data-pidx=\"" << pi << "\" title=\"Delete\">X</button>"
           << "</div></div>";

        if (!collapsed) {
            os << "<div class=\"phase-body\">"
               << "<div class=\"row-flex\">"
               << "<div class=\"field-col\" style=\"width:74dp;\"><span class=\"field-label\">Entry</span>"
               << "<input type=\"text\" class=\"text\" data-input=\"p-entry\" data-pidx=\"" << pi << "\" value=\"" << p.entry << "\" /></div>"
               << "<div class=\"field-col\" style=\"width:170dp;\"><span class=\"field-label\">" << EscapeXml(T("phaseIdLabel")) << "</span>"
               << "<input type=\"text\" class=\"text\" data-input=\"p-phaseid\" data-pidx=\"" << pi << "\" value=\"" << EscapeXml(p.phase_id) << "\" placeholder=\"e.g. 2407 10277\" /></div>"
               << "<div class=\"field-col\" style=\"width:110dp;\"><span class=\"field-label\">UIWorldMapArea</span>"
               << "<input type=\"text\" class=\"text\" data-input=\"p-uiwm\" data-pidx=\"" << pi << "\" value=\"" << p.ui_world_map_area_id << "\" /></div>"
               << "<div class=\"field-col\" style=\"flex:1;min-width:180dp;\"><span class=\"field-label\">" << EscapeXml(T("comment")) << "</span>"
               << "<input type=\"text\" class=\"text\" data-input=\"p-comment\" data-pidx=\"" << pi << "\" value=\"" << EscapeXml(p.comment) << "\" /></div>"
               << "</div>";

            // Flags & Legacy row
            os << "<div class=\"row-flex\" style=\"margin-top:4dp;\">"
               << "<div class=\"field-col\"><span class=\"field-label\">" << EscapeXml(T("flags")) << "</span><div class=\"row-flex\">"
               << "<label style=\"margin-right:10dp;font-size:12dp;\"><input type=\"checkbox\" class=\"checkbox\" data-action=\"toggle-pflag\" data-pidx=\"" << pi << "\" data-bit=\"1\"" << ((p.flags & 1) ? " checked=\"checked\"" : "") << " /> OVERWRITE (0x01)</label>"
               << "<label style=\"margin-right:10dp;font-size:12dp;\"><input type=\"checkbox\" class=\"checkbox\" data-action=\"toggle-pflag\" data-pidx=\"" << pi << "\" data-bit=\"2\"" << ((p.flags & 2) ? " checked=\"checked\"" : "") << " /> NO_MORE (0x02)</label>"
               << "<label style=\"margin-right:10dp;font-size:12dp;\"><input type=\"checkbox\" class=\"checkbox\" data-action=\"toggle-pflag\" data-pidx=\"" << pi << "\" data-bit=\"4\"" << ((p.flags & 4) ? " checked=\"checked\"" : "") << " /> NEGATE (0x04)</label>"
               << "</div></div>"
               << "<div class=\"field-col\" style=\"width:88dp;\"><span class=\"field-label\">Legacy Mask</span>"
               << "<input type=\"text\" class=\"text\" data-input=\"p-mask\" data-pidx=\"" << pi << "\" value=\"" << p.phasemask << "\" /></div>"
               << "<div class=\"field-col\" style=\"width:84dp;\"><span class=\"field-label\">PreloadMap</span>"
               << "<input type=\"text\" class=\"text\" data-input=\"p-preload\" data-pidx=\"" << pi << "\" value=\"" << p.preload_map_id << "\" /></div>"
               << "<div class=\"field-col\" style=\"width:84dp;\"><span class=\"field-label\">VisibleMap</span>"
               << "<input type=\"text\" class=\"text\" data-input=\"p-visible\" data-pidx=\"" << pi << "\" value=\"" << p.visible_map_id << "\" /></div>"
               << "</div>";

            // Quick Quest-Gate Preset Bar
            os << "<div class=\"preset-bar\">"
               << "<span style=\"font-size:11dp;font-weight:bold;color:#39d0d8;margin-right:6dp;\">Quick Gate:</span>"
               << "<input type=\"text\" class=\"text\" style=\"width:92dp;margin-right:6dp;\" data-input=\"preset-id\" data-key=\"" << p.entry << "\" value=\"" << EscapeXml(preset_val) << "\" placeholder=\"Quest/Spell/Lvl\" />"
               << "<button type=\"button\" class=\"preset-btn\" data-action=\"preset\" data-pidx=\"" << pi << "\" data-stype=\"23\" data-entry=\"" << p.entry << "\" data-kind=\"no_status\">No Status (14)</button>"
               << "<button type=\"button\" class=\"preset-btn\" data-action=\"preset\" data-pidx=\"" << pi << "\" data-stype=\"23\" data-entry=\"" << p.entry << "\" data-kind=\"taken\">Taken (9)</button>"
               << "<button type=\"button\" class=\"preset-btn\" data-action=\"preset\" data-pidx=\"" << pi << "\" data-stype=\"23\" data-entry=\"" << p.entry << "\" data-kind=\"rewarded\">Rewarded (8)</button>"
               << "<button type=\"button\" class=\"preset-btn\" data-action=\"preset\" data-pidx=\"" << pi << "\" data-stype=\"23\" data-entry=\"" << p.entry << "\" data-kind=\"not_rewarded\">Not Rewarded (!8)</button>"
               << "<button type=\"button\" class=\"preset-btn\" data-action=\"open-quest-range\" data-stype=\"23\" data-entry=\"" << p.entry << "\">" << EscapeXml(T("questRange")) << "...</button>"
               << "<button type=\"button\" class=\"preset-btn\" data-action=\"preset\" data-pidx=\"" << pi << "\" data-stype=\"23\" data-entry=\"" << p.entry << "\" data-kind=\"aura\">+Aura</button>"
               << "<button type=\"button\" class=\"preset-btn\" data-action=\"preset\" data-pidx=\"" << pi << "\" data-stype=\"23\" data-entry=\"" << p.entry << "\" data-kind=\"level\">Min Lvl</button>"
               << "<button type=\"button\" class=\"preset-btn\" data-action=\"add-cond\" data-stype=\"23\" data-entry=\"" << p.entry << "\" data-eg=\"0\">+ " << EscapeXml(T("addCondition")) << "</button>"
               << "</div>";

            // Render ElseGroups & Conditions
            if (else_groups.empty()) {
                os << "<div style=\"font-size:11dp;color:#8b949e;padding:4dp 2dp;\">No conditions (always active unless gated by OVERWRITE / flags).</div>";
            } else {
                for (const auto& [eg, cidxs] : else_groups) {
                    os << "<div class=\"glass-sub else-group-box\">"
                       << "<div class=\"row-flex\" style=\"justify-content:space-between;margin-bottom:4dp;\">"
                       << "<span class=\"badge badge-orange\">ElseGroup " << eg << (eg == 0 ? " (AND block)" : " (OR alternative)") << "</span>"
                       << "<button type=\"button\" class=\"btn-ghost\" style=\"padding:2dp 8dp;font-size:11dp;\" data-action=\"add-cond\" data-stype=\"23\" data-entry=\"" << p.entry << "\" data-eg=\"" << eg << "\">+ AND</button>"
                       << "</div>";

                    for (size_t ci : cidxs) {
                        const auto& c = ws_.phase_conds[ci];
                        auto meta = GetConditionFieldMeta(c.condition_type);
                        std::string cond_lbl = GetConditionLabel(c.condition_type);
                        std::string desc = DescribeCondition(c);
                        os << "<div class=\"cond-row-box\">"
                           << "<div class=\"row-flex\" style=\"justify-content:space-between;\">"
                           << "<div class=\"row-flex\">"
                           << "<div class=\"searchable-trigger\" data-action=\"open-cond-popup\" data-stype=\"23\" data-cidx=\"" << ci << "\" title=\"" << EscapeXml(GetConditionTooltip(c.condition_type)) << "\">"
                           << "<span>" << c.condition_type << ": " << EscapeXml(cond_lbl) << "</span><span style=\"color:#39d0d8;\">v</span></div>"
                           << "<div class=\"field-col\" style=\"width:62dp;\"><span class=\"field-label\">ElseGrp</span>"
                           << "<input type=\"text\" class=\"text\" data-input=\"c-eg\" data-stype=\"23\" data-cidx=\"" << ci << "\" value=\"" << c.else_group << "\" /></div>"
                           << "<label style=\"font-size:12dp;margin-right:8dp;\"><input type=\"checkbox\" class=\"checkbox\" data-action=\"toggle-cneg\" data-stype=\"23\" data-cidx=\"" << ci << "\"" << (c.negative ? " checked=\"checked\"" : "") << " /> NOT (!)</label>"
                           << "<div class=\"field-col\" style=\"width:95dp;\"><span class=\"field-label\">" << EscapeXml(settings_.lang == Lang::Hu ? meta.val1.label_hu : meta.val1.label_en) << "</span>"
                           << "<input type=\"text\" class=\"text\" data-input=\"c-v1\" data-stype=\"23\" data-cidx=\"" << ci << "\" value=\"" << c.val1 << "\" /></div>";
                        if (meta.val2.used || c.val2 != 0) {
                            os << "<div class=\"field-col\" style=\"width:85dp;\"><span class=\"field-label\">" << EscapeXml(settings_.lang == Lang::Hu ? meta.val2.label_hu : meta.val2.label_en) << "</span>"
                               << "<input type=\"text\" class=\"text\" data-input=\"c-v2\" data-stype=\"23\" data-cidx=\"" << ci << "\" value=\"" << c.val2 << "\" /></div>";
                        }
                        if (meta.val3.used || c.val3 != 0) {
                            os << "<div class=\"field-col\" style=\"width:85dp;\"><span class=\"field-label\">" << EscapeXml(settings_.lang == Lang::Hu ? meta.val3.label_hu : meta.val3.label_en) << "</span>"
                               << "<input type=\"text\" class=\"text\" data-input=\"c-v3\" data-stype=\"23\" data-cidx=\"" << ci << "\" value=\"" << c.val3 << "\" /></div>";
                        }
                        os << "<div class=\"field-col\" style=\"min-width:130dp;flex:1;\"><span class=\"field-label\">Comment</span>"
                           << "<input type=\"text\" class=\"text\" data-input=\"c-cmt\" data-stype=\"23\" data-cidx=\"" << ci << "\" value=\"" << EscapeXml(c.comment) << "\" /></div>"
                           << "</div>"
                           << "<button type=\"button\" class=\"hdr-icon-btn danger\" data-action=\"del-cond\" data-stype=\"23\" data-cidx=\"" << ci << "\">X</button>"
                           << "</div>"
                           << "<div style=\"font-size:11dp;color:#39d0d8;\">" << EscapeXml(desc) << "</div>"
                           << "</div>";
                    }
                    os << "</div>";
                }
            }

            os << "</div>";
        }
        os << "</div>";
    }

    os << "<button type=\"button\" class=\"full-dashed-btn\" data-action=\"add-phase\">+ " << EscapeXml(T("addPhase")) << "</button>";

    // phase_area section
    os << "<div class=\"glass-card\" style=\"padding:12dp 14dp;margin-top:14dp;\">"
       << "<div class=\"row-flex\" style=\"justify-content:space-between;margin-bottom:8dp;\">"
       << "<span style=\"font-weight:bold;color:#bc8cff;\">" << EscapeXml(T("phaseAreaTitle")) << " (" << ws_.phase_areas.size() << ")</span>"
       << "<div class=\"row-flex\">"
       << "<input type=\"text\" class=\"text\" style=\"width:90dp;\" data-input=\"pa-new-area\" value=\"" << EscapeXml(new_phase_area_area_) << "\" placeholder=\"AreaID\" />"
       << "<input type=\"text\" class=\"text\" style=\"width:90dp;\" data-input=\"pa-new-phase\" value=\"" << EscapeXml(new_phase_area_phase_) << "\" placeholder=\"PhaseID\" />"
       << "<button type=\"button\" class=\"btn-primary\" data-action=\"add-phase-area\">+ Add</button>"
       << "</div></div>";

    for (size_t i = 0; i < ws_.phase_areas.size(); ++i) {
        const auto& pa = ws_.phase_areas[i];
        os << "<div class=\"spawn-row\">"
           << "<span class=\"badge badge-purple\">Area " << pa.area_id << "</span>"
           << "<span class=\"badge badge-cyan\">PhaseId " << pa.phase_id << "</span>"
           << (pa.marked_delete ? "<span class=\"badge badge-red\">DELETE</span>" : "<span class=\"badge badge-green\">ACTIVE</span>")
           << "<button type=\"button\" class=\"btn-ghost\" data-action=\"toggle-pa-del\" data-idx=\"" << i << "\">" << EscapeXml(pa.marked_delete ? T("restore") : T("markDelete")) << "</button>"
           << "<button type=\"button\" class=\"hdr-icon-btn danger\" data-action=\"rm-pa\" data-idx=\"" << i << "\">X</button>"
           << "</div>";
    }
    os << "</div>";

    body->SetInnerRML(os.str());
}

void PhaserController::RenderTerrainTab() {
    if (!doc_) return;
    Rml::Element* body = doc_->GetElementById("content-body");
    if (!body) return;

    std::ostringstream os;

    // 1. terrain_swap_defaults
    os << "<div class=\"glass-card\" style=\"padding:12dp 14dp;margin-bottom:12dp;\">"
       << "<div class=\"row-flex\" style=\"justify-content:space-between;margin-bottom:8dp;\">"
       << "<span style=\"font-weight:bold;color:#39d0d8;\">" << EscapeXml(T("terrainDefaultsTitle")) << " (" << ws_.terrain_defaults.size() << ")</span>"
       << "<div class=\"row-flex\">"
       << "<input type=\"text\" class=\"text\" style=\"width:95dp;\" data-input=\"td-new-map\" value=\"" << EscapeXml(new_terrain_map_) << "\" placeholder=\"MapID\" />"
       << "<input type=\"text\" class=\"text\" style=\"width:120dp;\" data-input=\"td-new-swap\" value=\"" << EscapeXml(new_terrain_swap_) << "\" placeholder=\"TerrainSwapMap\" />"
       << "<button type=\"button\" class=\"btn-primary\" data-action=\"add-td\">+ " << EscapeXml(T("addTerrainDefault")) << "</button>"
       << "</div></div>";
    for (size_t i = 0; i < ws_.terrain_defaults.size(); ++i) {
        const auto& td = ws_.terrain_defaults[i];
        os << "<div class=\"spawn-row\">"
           << "<span class=\"badge badge-blue\">Map " << td.map_id << "</span>"
           << "<span class=\"badge badge-cyan\">TerrainSwapMap " << td.terrain_swap_map << "</span>"
           << "<button type=\"button\" class=\"hdr-icon-btn danger\" data-action=\"del-td\" data-idx=\"" << i << "\">X</button>"
           << "</div>";
    }
    os << "</div>";

    // 2. terrain_worldmap
    os << "<div class=\"glass-card\" style=\"padding:12dp 14dp;margin-bottom:12dp;\">"
       << "<div class=\"row-flex\" style=\"justify-content:space-between;margin-bottom:8dp;\">"
       << "<span style=\"font-weight:bold;color:#bc8cff;\">" << EscapeXml(T("terrainWorldMapTitle")) << " (" << ws_.terrain_worldmaps.size() << ")</span>"
       << "<div class=\"row-flex\">"
       << "<input type=\"text\" class=\"text\" style=\"width:120dp;\" data-input=\"wm-new-swap\" value=\"" << EscapeXml(new_wm_swap_) << "\" placeholder=\"TerrainSwapMap\" />"
       << "<input type=\"text\" class=\"text\" style=\"width:120dp;\" data-input=\"wm-new-area\" value=\"" << EscapeXml(new_wm_area_) << "\" placeholder=\"WorldMapArea\" />"
       << "<button type=\"button\" class=\"btn-primary\" data-action=\"add-wm\">+ " << EscapeXml(T("addWorldMap")) << "</button>"
       << "</div></div>";
    for (size_t i = 0; i < ws_.terrain_worldmaps.size(); ++i) {
        const auto& wm = ws_.terrain_worldmaps[i];
        os << "<div class=\"spawn-row\">"
           << "<span class=\"badge badge-cyan\">TerrainSwapMap " << wm.terrain_swap_map << "</span>"
           << "<span class=\"badge badge-purple\">WorldMapArea " << wm.world_map_area << "</span>"
           << "<button type=\"button\" class=\"hdr-icon-btn danger\" data-action=\"del-wm\" data-idx=\"" << i << "\">X</button>"
           << "</div>";
    }
    os << "</div>";

    // 3. Terrain Swap Conditions (SourceType = 35)
    os << "<div class=\"glass-card\" style=\"padding:12dp 14dp;\">"
       << "<div class=\"row-flex\" style=\"justify-content:space-between;margin-bottom:8dp;\">"
       << "<span style=\"font-weight:bold;color:#3fb950;\">" << EscapeXml(T("terrainCondsTitle")) << " (" << ws_.terrain_conds.size() << ")</span>"
       << "<div class=\"row-flex\">"
       << "<input type=\"text\" class=\"text\" style=\"width:120dp;\" data-input=\"tc-new-entry\" value=\"" << EscapeXml(new_terrain_cond_entry_) << "\" placeholder=\"TerrainSwapMap\" />"
       << "<button type=\"button\" class=\"btn-primary\" data-action=\"add-tcond\">+ " << EscapeXml(T("addCondition")) << "</button>"
       << "<button type=\"button\" class=\"btn-blue\" data-action=\"open-quest-range\" data-stype=\"35\" data-entry=\"0\">" << EscapeXml(T("questRange")) << "...</button>"
       << "</div></div>";

    for (size_t ci = 0; ci < ws_.terrain_conds.size(); ++ci) {
        const auto& c = ws_.terrain_conds[ci];
        auto meta = GetConditionFieldMeta(c.condition_type);
        os << "<div class=\"cond-row-box\">"
           << "<div class=\"row-flex\" style=\"justify-content:space-between;\">"
           << "<div class=\"row-flex\">"
           << "<div class=\"field-col\" style=\"width:96dp;\"><span class=\"field-label\">SwapMap</span>"
           << "<input type=\"text\" class=\"text\" data-input=\"c-entry\" data-stype=\"35\" data-cidx=\"" << ci << "\" value=\"" << c.source_entry << "\" /></div>"
           << "<div class=\"field-col\" style=\"width:62dp;\"><span class=\"field-label\">ElseGrp</span>"
           << "<input type=\"text\" class=\"text\" data-input=\"c-eg\" data-stype=\"35\" data-cidx=\"" << ci << "\" value=\"" << c.else_group << "\" /></div>"
           << "<div class=\"searchable-trigger\" data-action=\"open-cond-popup\" data-stype=\"35\" data-cidx=\"" << ci << "\">"
           << "<span>" << c.condition_type << ": " << EscapeXml(GetConditionLabel(c.condition_type)) << "</span><span>v</span></div>"
           << "<label style=\"font-size:12dp;margin-right:8dp;\"><input type=\"checkbox\" class=\"checkbox\" data-action=\"toggle-cneg\" data-stype=\"35\" data-cidx=\"" << ci << "\"" << (c.negative ? " checked=\"checked\"" : "") << " /> NOT (!)</label>"
           << "<div class=\"field-col\" style=\"width:95dp;\"><span class=\"field-label\">" << EscapeXml(settings_.lang == Lang::Hu ? meta.val1.label_hu : meta.val1.label_en) << "</span>"
           << "<input type=\"text\" class=\"text\" data-input=\"c-v1\" data-stype=\"35\" data-cidx=\"" << ci << "\" value=\"" << c.val1 << "\" /></div>";
        if (meta.val2.used || c.val2 != 0) {
            os << "<div class=\"field-col\" style=\"width:85dp;\"><span class=\"field-label\">" << EscapeXml(settings_.lang == Lang::Hu ? meta.val2.label_hu : meta.val2.label_en) << "</span>"
               << "<input type=\"text\" class=\"text\" data-input=\"c-v2\" data-stype=\"35\" data-cidx=\"" << ci << "\" value=\"" << c.val2 << "\" /></div>";
        }
        os << "<div class=\"field-col\" style=\"min-width:130dp;flex:1;\"><span class=\"field-label\">Comment</span>"
           << "<input type=\"text\" class=\"text\" data-input=\"c-cmt\" data-stype=\"35\" data-cidx=\"" << ci << "\" value=\"" << EscapeXml(c.comment) << "\" /></div>"
           << "</div>"
           << "<button type=\"button\" class=\"hdr-icon-btn danger\" data-action=\"del-cond\" data-stype=\"35\" data-cidx=\"" << ci << "\">X</button>"
           << "</div>"
           << "<div style=\"font-size:11dp;color:#39d0d8;\">" << EscapeXml(DescribeCondition(c)) << "</div>"
           << "</div>";
    }
    os << "</div>";

    body->SetInnerRML(os.str());
}

std::vector<size_t> PhaserController::FilteredSpawnIndices() const {
    std::vector<size_t> res;
    std::string flt = ToLower(spawn_search_);
    for (size_t i = 0; i < ws_.spawns.size(); ++i) {
        const auto& s = ws_.spawns[i];
        if (spawn_filter_ == SpawnFilter::Creatures && s.is_gameobject) continue;
        if (spawn_filter_ == SpawnFilter::GameObjects && !s.is_gameobject) continue;
        if (spawn_filter_ == SpawnFilter::LegacyMask && s.phase_mask <= 1) continue;
        if (spawn_filter_ == SpawnFilter::Unphased && (!s.phase_id.empty() || s.phase_mask > 1)) continue;
        if (!flt.empty()) {
            std::string hay = ToLower(s.name + " " + std::to_string(s.guid) + " " + std::to_string(s.entry) + " " + std::to_string(s.area_id) + " " + s.phase_id);
            if (hay.find(flt) == std::string::npos) continue;
        }
        res.push_back(i);
    }
    return res;
}

void PhaserController::RenderSpawnsTab() {
    if (!doc_) return;
    Rml::Element* body = doc_->GetElementById("content-body");
    if (!body) return;

    auto filtered = FilteredSpawnIndices();
    std::ostringstream os;

    // Load from DB bar + Filters
    os << "<div class=\"glass-card toolbar-card\">"
       << "<div class=\"row-flex\">"
       << "<input type=\"text\" class=\"text\" style=\"width:95dp;\" data-input=\"sp-load-map\" value=\"" << EscapeXml(spawn_load_map_id_) << "\" placeholder=\"MapID\" />"
       << "<button type=\"button\" class=\"btn-primary\" data-action=\"load-spawns-all\">Load Map Spawns</button>"
       << "<button type=\"button\" class=\"btn-orange\" data-action=\"load-spawns-legacy\">Load phaseMask &gt; 1</button>"
       << "</div>"
       << "<div class=\"row-flex\">"
       << "<button type=\"button\" class=\"seg-btn" << (spawn_filter_ == SpawnFilter::All ? " active" : "") << "\" data-action=\"sp-filter\" data-f=\"0\">" << EscapeXml(T("spawnsFilterAll")) << "</button>"
       << "<button type=\"button\" class=\"seg-btn" << (spawn_filter_ == SpawnFilter::Creatures ? " active" : "") << "\" data-action=\"sp-filter\" data-f=\"1\">" << EscapeXml(T("spawnsFilterNpc")) << "</button>"
       << "<button type=\"button\" class=\"seg-btn" << (spawn_filter_ == SpawnFilter::GameObjects ? " active" : "") << "\" data-action=\"sp-filter\" data-f=\"2\">" << EscapeXml(T("spawnsFilterGo")) << "</button>"
       << "<button type=\"button\" class=\"seg-btn" << (spawn_filter_ == SpawnFilter::LegacyMask ? " active" : "") << "\" data-action=\"sp-filter\" data-f=\"3\">" << EscapeXml(T("spawnsFilterLegacy")) << "</button>"
       << "<button type=\"button\" class=\"seg-btn" << (spawn_filter_ == SpawnFilter::Unphased ? " active" : "") << "\" data-action=\"sp-filter\" data-f=\"4\">" << EscapeXml(T("spawnsFilterUnphased")) << "</button>"
       << "<input type=\"text\" class=\"text\" style=\"width:170dp;\" data-input=\"sp-search\" value=\"" << EscapeXml(spawn_search_) << "\" placeholder=\"GUID / Entry / Name / Area\" />"
       << "</div></div>";

    // Bulk migration actions
    os << "<div class=\"glass-card toolbar-card\">"
       << "<div class=\"row-flex\">"
       << "<button type=\"button\" class=\"btn-ghost\" data-action=\"sp-sel-all\">" << EscapeXml(T("selectAll")) << " (" << filtered.size() << ")</button>"
       << "<button type=\"button\" class=\"btn-ghost\" data-action=\"sp-desel-all\">" << EscapeXml(T("deselectAll")) << "</button>"
       << "<input type=\"text\" class=\"text\" style=\"width:110dp;\" data-input=\"sp-bulk-phase\" value=\"" << EscapeXml(bulk_spawn_phase_id_) << "\" placeholder=\"PhaseId(s)\" />"
       << "<button type=\"button\" class=\"btn-green\" data-action=\"sp-apply-selected\">" << EscapeXml(T("applyPhaseSelected")) << " (" << selected_spawn_keys_.size() << ")</button>"
       << "<button type=\"button\" class=\"btn-orange\" data-action=\"sp-clear-mask\">" << EscapeXml(T("clearLegacyMasks")) << "</button>"
       << "</div>"
       << "<div class=\"row-flex\">"
       << "<input type=\"text\" class=\"text\" style=\"width:68dp;\" data-input=\"sp-map-src\" value=\"" << EscapeXml(map_mask_src_) << "\" placeholder=\"Mask\" />"
       << "<span style=\"color:#8b949e;\">-&gt;</span>"
       << "<input type=\"text\" class=\"text\" style=\"width:90dp;\" data-input=\"sp-map-dst\" value=\"" << EscapeXml(map_mask_dst_) << "\" placeholder=\"PhaseId\" />"
       << "<button type=\"button\" class=\"btn-blue\" data-action=\"sp-map-mask\">" << EscapeXml(T("mapMaskBtn")) << "</button>"
       << "</div></div>";

    size_t max_show = std::min<size_t>(filtered.size(), 200);
    if (filtered.size() > 200) {
        os << "<div style=\"font-size:11dp;color:#d29922;margin-bottom:6dp;\">Showing first 200 of " << filtered.size() << " matching spawns. Refine search or use bulk buttons (which act on all selected).</div>";
    }
    for (size_t k = 0; k < max_show; ++k) {
        size_t idx = filtered[k];
        const auto& s = ws_.spawns[idx];
        bool sel = selected_spawn_keys_.count(SpawnKey(s)) > 0;
        os << "<div class=\"spawn-row" << (s.Modified() ? " modified" : "") << "\">"
           << "<input type=\"checkbox\" class=\"checkbox\" data-action=\"sp-toggle\" data-sidx=\"" << idx << "\"" << (sel ? " checked=\"checked\"" : "") << " />"
           << "<span class=\"badge " << (s.is_gameobject ? "badge-purple" : "badge-blue") << "\">" << (s.is_gameobject ? "GO" : "NPC") << "</span>"
           << "<span style=\"width:75dp;font-size:12dp;\">#" << s.guid << "</span>"
           << "<span style=\"width:65dp;font-size:12dp;color:#8b949e;\">e:" << s.entry << "</span>"
           << "<span style=\"flex:1;font-size:12dp;\">" << EscapeXml(s.name) << " <span style=\"color:#6e7681;\">(Area " << s.area_id << ")</span></span>"
           << "<span class=\"badge " << (s.phase_mask > 1 ? "badge-orange" : "badge-cyan") << "\">mask:" << s.phase_mask << "</span>"
           << "<input type=\"text\" class=\"text\" style=\"width:120dp;\" data-input=\"sp-phaseid\" data-sidx=\"" << idx << "\" value=\"" << EscapeXml(s.phase_id) << "\" placeholder=\"PhaseId\" />"
           << "</div>";
    }
    if (filtered.empty()) {
        os << "<div class=\"glass-card\" style=\"padding:20dp;text-align:center;color:#8b949e;\">No spawns loaded or matching current filter.</div>";
    }

    body->SetInnerRML(os.str());
}

void PhaserController::RenderAuditTab() {
    if (!doc_) return;
    Rml::Element* body = doc_->GetElementById("content-body");
    if (!body) return;

    auto issues = AuditWorkspace(ws_);
    std::ostringstream os;
    os << "<div class=\"glass-card toolbar-card\">"
       << "<span style=\"font-weight:bold;color:#39d0d8;\">" << EscapeXml(T("auditTitle")) << "</span>"
       << "<span class=\"badge badge-cyan\">" << issues.size() << " findings</span>"
       << "</div>";

    if (issues.empty()) {
        os << "<div class=\"audit-item info\"><span>" << EscapeXml(T("auditClean")) << "</span></div>";
    } else {
        for (const auto& it : issues) {
            os << "<div class=\"audit-item " << EscapeXml(it.severity) << "\">"
               << "<div>"
               << "<span class=\"badge badge-" << (it.severity == "error" ? "red" : (it.severity == "warn" ? "orange" : "blue")) << "\" style=\"margin-right:8dp;\">" << EscapeXml(it.category) << "</span>"
               << "<span>" << EscapeXml(it.message) << "</span>"
               << "</div>";
            if (!it.fix_action.empty()) {
                os << "<button type=\"button\" class=\"btn-primary\" data-action=\"quick-fix\" data-fix=\"" << EscapeXml(it.fix_action) << "\" data-entry=\"" << it.fix_entry << "\">" << EscapeXml(T("quickFix")) << "</button>";
            }
            os << "</div>";
        }
    }

    body->SetInnerRML(os.str());
}

void PhaserController::RenderSqlTab() {
    if (!doc_) return;
    Rml::Element* body = doc_->GetElementById("content-body");
    if (!body) return;

    std::string sql = GenerateWorkspaceSql(ws_, true);
    std::ostringstream os;
    os << "<div class=\"glass-card sql-panel\">"
       << "<div class=\"sql-header\">"
       << "<div class=\"row-flex\">"
       << "<span style=\"font-weight:bold;color:#39d0d8;margin-right:10dp;\">" << EscapeXml(T("sqlTitle")) << "</span>"
       << "<label style=\"font-size:12dp;margin-right:10dp;\"><input type=\"checkbox\" class=\"checkbox\" data-action=\"sql-opt\" data-opt=\"phases\"" << (ws_.include_phases_in_sql ? " checked=\"checked\"" : "") << " /> " << EscapeXml(T("incPhases")) << "</label>"
       << "<label style=\"font-size:12dp;margin-right:10dp;\"><input type=\"checkbox\" class=\"checkbox\" data-action=\"sql-opt\" data-opt=\"terrain\"" << (ws_.include_terrain_in_sql ? " checked=\"checked\"" : "") << " /> " << EscapeXml(T("incTerrain")) << "</label>"
       << "<label style=\"font-size:12dp;margin-right:10dp;\"><input type=\"checkbox\" class=\"checkbox\" data-action=\"sql-opt\" data-opt=\"pa\"" << (ws_.include_phase_area_in_sql ? " checked=\"checked\"" : "") << " /> " << EscapeXml(T("incPhaseArea")) << "</label>"
       << "<label style=\"font-size:12dp;margin-right:10dp;\"><input type=\"checkbox\" class=\"checkbox\" data-action=\"sql-opt\" data-opt=\"spawns\"" << (ws_.include_spawns_in_sql ? " checked=\"checked\"" : "") << " /> " << EscapeXml(T("incSpawns")) << "</label>"
       << "<label style=\"font-size:12dp;\"><input type=\"checkbox\" class=\"checkbox\" data-action=\"sql-opt\" data-opt=\"cleanup\"" << (ws_.include_catchall_phasemask_cleanup ? " checked=\"checked\"" : "") << " /> " << EscapeXml(T("incCleanup")) << "</label>"
       << "</div>"
       << "<div class=\"row-flex\">"
       << "<button type=\"button\" class=\"btn-ghost\" data-action=\"copy-sql\">" << EscapeXml(T("copy")) << "</button>"
       << "<button type=\"button\" class=\"btn-green\" data-action=\"export-sql\">" << EscapeXml(T("export")) << "</button>"
       << "</div></div>"
       << "<div class=\"sql-code-box\">" << HighlightSqlToRml(sql) << "</div>"
       << "</div>";

    body->SetInnerRML(os.str());
}

void PhaserController::RenderModal() {
    if (!doc_) return;
    Rml::Element* root = doc_->GetElementById("modal-root");
    if (!root) return;

    if (active_modal_ == ActiveModal::None) {
        root->SetInnerRML("");
        return;
    }

    std::ostringstream os;
    os << "<div class=\"modal-overlay\">";

    if (active_modal_ == ActiveModal::Db) {
        os << "<div class=\"modal-box\">"
           << "<div class=\"modal-header\"><div class=\"modal-title\">" << EscapeXml(T("dbConnection")) << "</div>"
           << "<button type=\"button\" class=\"hdr-icon-btn\" data-action=\"close-modal\">X</button></div>"
           << "<div class=\"modal-body\">"
           << "<div class=\"form-row-2\">"
           << "<div class=\"field-col\"><span class=\"field-label\">" << EscapeXml(T("host")) << "</span><input type=\"text\" class=\"text\" data-input=\"db-host\" value=\"" << EscapeXml(db_draft_.host) << "\" /></div>"
           << "<div class=\"field-col\"><span class=\"field-label\">" << EscapeXml(T("port")) << "</span><input type=\"text\" class=\"text\" data-input=\"db-port\" value=\"" << db_draft_.port << "\" /></div>"
           << "</div>"
           << "<div class=\"form-row-2\">"
           << "<div class=\"field-col\"><span class=\"field-label\">" << EscapeXml(T("user")) << "</span><input type=\"text\" class=\"text\" data-input=\"db-user\" value=\"" << EscapeXml(db_draft_.user) << "\" /></div>"
           << "<div class=\"field-col\"><span class=\"field-label\">" << EscapeXml(T("password")) << "</span><input type=\"password\" class=\"password\" data-input=\"db-pass\" value=\"" << EscapeXml(db_draft_.password) << "\" /></div>"
           << "</div>"
           << "<div class=\"field-col\"><span class=\"field-label\">" << EscapeXml(T("dbName")) << "</span><input type=\"text\" class=\"text\" data-input=\"db-name\" value=\"" << EscapeXml(db_draft_.database) << "\" /></div>";
        if (!db_modal_status_.empty()) {
            os << "<div class=\"msg-banner " << (db_modal_success_ ? "success" : "error") << "\">" << EscapeXml(db_modal_status_) << "</div>";
        }
        os << "</div><div class=\"modal-footer\">"
           << "<button type=\"button\" class=\"btn-ghost\" data-action=\"db-test\"" << (db_busy_ ? " disabled=\"disabled\"" : "") << ">Test</button>"
           << "<button type=\"button\" class=\"btn-primary\" data-action=\"db-connect\"" << (db_busy_ ? " disabled=\"disabled\"" : "") << ">" << EscapeXml(T("connect")) << "</button>"
           << "<button type=\"button\" class=\"btn-ghost\" data-action=\"close-modal\">" << EscapeXml(T("cancel")) << "</button>"
           << "</div></div>";
    } else if (active_modal_ == ActiveModal::Options) {
        os << "<div class=\"modal-box\">"
           << "<div class=\"modal-header\"><div class=\"modal-title\">" << EscapeXml(T("options")) << "</div>"
           << "<button type=\"button\" class=\"hdr-icon-btn\" data-action=\"close-modal\">X</button></div>"
           << "<div class=\"modal-body\">"
           << "<div class=\"field-label\">" << EscapeXml(T("language")) << "</div>"
           << "<div class=\"toggle-group\" style=\"margin-bottom:12dp;\">"
           << "<button type=\"button\" class=\"toggle-btn" << (settings_.lang == Lang::En ? " active" : "") << "\" data-action=\"set-lang\" data-val=\"0\">English</button>"
           << "<button type=\"button\" class=\"toggle-btn" << (settings_.lang == Lang::Hu ? " active" : "") << "\" data-action=\"set-lang\" data-val=\"1\">Magyar</button>"
           << "</div>"
           << "<div class=\"field-label\">" << EscapeXml(T("theme")) << "</div>"
           << "<div class=\"toggle-group\">"
           << "<button type=\"button\" class=\"toggle-btn" << (settings_.theme == Theme::Dark ? " active" : "") << "\" data-action=\"set-theme\" data-val=\"0\">" << EscapeXml(T("dark")) << "</button>"
           << "<button type=\"button\" class=\"toggle-btn" << (settings_.theme == Theme::Light ? " active" : "") << "\" data-action=\"set-theme\" data-val=\"1\">" << EscapeXml(T("light")) << "</button>"
           << "</div>"
           << "</div><div class=\"modal-footer\">"
           << "<button type=\"button\" class=\"btn-primary\" data-action=\"close-modal\">" << EscapeXml(T("close")) << "</button>"
           << "</div></div>";
    } else if (active_modal_ == ActiveModal::ImportSql) {
        os << "<div class=\"modal-box wide\">"
           << "<div class=\"modal-header\"><div class=\"modal-title\">" << EscapeXml(T("import")) << "</div>"
           << "<button type=\"button\" class=\"hdr-icon-btn\" data-action=\"close-modal\">X</button></div>"
           << "<div class=\"modal-body\">"
           << "<div style=\"margin-bottom:8dp;\"><button type=\"button\" class=\"btn-blue\" data-action=\"import-pick-file\">Choose .sql File...</button></div>"
           << "<textarea data-input=\"import-sql\" style=\"width:100%;height:260dp;font-family:Consolas;font-size:12dp;\">" << EscapeXml(import_sql_text_) << "</textarea>"
           << "</div><div class=\"modal-footer\">"
           << "<button type=\"button\" class=\"btn-primary\" data-action=\"import-run\">Parse &amp; Load</button>"
           << "<button type=\"button\" class=\"btn-ghost\" data-action=\"close-modal\">" << EscapeXml(T("cancel")) << "</button>"
           << "</div></div>";
    } else if (active_modal_ == ActiveModal::NewZone) {
        os << "<div class=\"modal-box\">"
           << "<div class=\"modal-header\"><div class=\"modal-title\">" << EscapeXml(T("newZone")) << "</div>"
           << "<button type=\"button\" class=\"hdr-icon-btn\" data-action=\"close-modal\">X</button></div>"
           << "<div class=\"modal-body\">"
           << "<div class=\"form-row-2\">"
           << "<div class=\"field-col\"><span class=\"field-label\">" << EscapeXml(T("zoneId")) << "</span><input type=\"text\" class=\"text\" data-input=\"nz-zone\" value=\"" << EscapeXml(new_zone_id_input_) << "\" placeholder=\"e.g. 4714\" /></div>"
           << "<div class=\"field-col\"><span class=\"field-label\">" << EscapeXml(T("mapIdOpt")) << "</span><input type=\"text\" class=\"text\" data-input=\"nz-map\" value=\"" << EscapeXml(new_zone_map_input_) << "\" placeholder=\"e.g. 654\" /></div>"
           << "</div>"
           << "</div><div class=\"modal-footer\">"
           << "<button type=\"button\" class=\"btn-primary\" data-action=\"create-new-zone\">" << EscapeXml(T("create")) << "</button>"
           << "<button type=\"button\" class=\"btn-ghost\" data-action=\"close-modal\">" << EscapeXml(T("cancel")) << "</button>"
           << "</div></div>";
    } else if (active_modal_ == ActiveModal::QuestRange) {
        os << "<div class=\"modal-box\">"
           << "<div class=\"modal-header\"><div class=\"modal-title\">" << EscapeXml(T("questRange")) << " (Entry " << qr_source_entry_ << ")</div>"
           << "<button type=\"button\" class=\"hdr-icon-btn\" data-action=\"close-modal\">X</button></div>"
           << "<div class=\"modal-body\">"
           << "<div class=\"form-row-2\">"
           << "<div class=\"field-col\"><span class=\"field-label\">Start Quest ID</span><input type=\"text\" class=\"text\" data-input=\"qr-start\" value=\"" << EscapeXml(qr_start_quest_) << "\" placeholder=\"e.g. 14098\" /></div>"
           << "<div class=\"field-col\"><span class=\"field-label\">End Quest ID (NOT rewarded)</span><input type=\"text\" class=\"text\" data-input=\"qr-end\" value=\"" << EscapeXml(qr_end_quest_) << "\" placeholder=\"e.g. 14154\" /></div>"
           << "</div>"
           << "<label style=\"font-size:12dp;\"><input type=\"checkbox\" class=\"checkbox\" data-action=\"toggle-qr-mode\"" << (qr_start_rewarded_ ? " checked=\"checked\"" : "") << " /> Start Quest must be REWARDED (unchecked = TAKEN/active)</label>"
           << "</div><div class=\"modal-footer\">"
           << "<button type=\"button\" class=\"btn-primary\" data-action=\"apply-quest-range\">Add Quest Chain Conditions</button>"
           << "<button type=\"button\" class=\"btn-ghost\" data-action=\"close-modal\">" << EscapeXml(T("cancel")) << "</button>"
           << "</div></div>";
    }

    os << "</div>";
    root->SetInnerRML(os.str());
}

void PhaserController::RenderPopup() {
    if (!doc_) return;
    Rml::Element* root = doc_->GetElementById("popup-root");
    if (!root) return;

    if (!cond_popup_open_) {
        root->SetInnerRML("");
        return;
    }

    const auto& cond_vec = CondVecForType(cond_popup_source_type_);
    int current_type = cond_popup_index_ < cond_vec.size() ? cond_vec[cond_popup_index_].condition_type : 0;

    std::string flt = ToLower(cond_popup_filter_);
    std::ostringstream os;
    os << "<div class=\"popup-backdrop\" data-action=\"close-popup\"></div>"
       << "<div class=\"floating-popup\" style=\"left:" << static_cast<int>(cond_popup_x_) << "dp;top:" << static_cast<int>(cond_popup_y_) << "dp;\">"
       << "<input type=\"text\" class=\"text\" data-input=\"popup-filter\" value=\"" << EscapeXml(cond_popup_filter_) << "\" placeholder=\"Search condition type...\" />"
       << "<div class=\"popup-list\">";

    for (const auto& opt : GetAllConditionTypes()) {
        std::string title = std::to_string(opt.value) + ": " + opt.label;
        if (!flt.empty()) {
            std::string hay = ToLower(title + " " + opt.comment);
            if (hay.find(flt) == std::string::npos) continue;
        }
        bool sel = (opt.value == current_type);
        os << "<div class=\"popup-item" << (sel ? " selected" : "") << "\" data-action=\"pick-cond\" data-val=\"" << opt.value << "\">"
           << "<span class=\"popup-item-title\">" << EscapeXml(title) << "</span>"
           << "<span class=\"popup-item-desc\">" << EscapeXml(opt.comment) << "</span>"
           << "</div>";
    }
    os << "</div></div>";
    root->SetInnerRML(os.str());
}

void PhaserController::RenderToast() {
    if (!doc_) return;
    Rml::Element* root = doc_->GetElementById("toast-root");
    if (!root) return;
    if (toast_msg_.empty()) {
        root->SetInnerRML("");
        return;
    }
    root->SetInnerRML("<div class=\"toast " + EscapeXml(toast_kind_) + "\">" + EscapeXml(toast_msg_) + "</div>");
}

std::vector<ConditionRow>& PhaserController::CondVecForType(int32_t source_type) {
    return (source_type == 35) ? ws_.terrain_conds : ws_.phase_conds;
}

const std::vector<ConditionRow>& PhaserController::CondVecForType(int32_t source_type) const {
    return (source_type == 35) ? ws_.terrain_conds : ws_.phase_conds;
}

void PhaserController::HandleClick(Rml::Element* target) {
    Rml::String action;
    Rml::Element* el = FindAncestorWithAttr(target, "data-action", action);
    if (!el) return;

    if (action == "open-options") { active_modal_ = ActiveModal::Options; RenderModal(); return; }
    if (action == "open-db") { db_draft_ = settings_.db; db_modal_status_.clear(); active_modal_ = ActiveModal::Db; RenderModal(); return; }
    if (action == "open-import") { active_modal_ = ActiveModal::ImportSql; RenderModal(); return; }
    if (action == "open-new-zone") { active_modal_ = ActiveModal::NewZone; RenderModal(); return; }
    if (action == "close-modal") { active_modal_ = ActiveModal::None; RenderModal(); return; }
    if (action == "close-popup") { cond_popup_open_ = false; RenderPopup(); return; }

    if (action == "set-lang") {
        settings_.lang = (ParseU32(el->GetAttribute<Rml::String>("data-val", "0")) == 1) ? Lang::Hu : Lang::En;
        storage_.SaveSettings(settings_);
        RenderAll();
        return;
    }
    if (action == "set-theme") {
        settings_.theme = (ParseU32(el->GetAttribute<Rml::String>("data-val", "0")) == 1) ? Theme::Light : Theme::Dark;
        storage_.SaveSettings(settings_);
        ApplyThemeClass();
        RenderAll();
        return;
    }

    if (action == "db-test") { StartTestDbConnection(); return; }
    if (action == "db-connect") { StartConnectDb(); return; }

    if (action == "sb-load-zone") {
        uint32_t zid = ParseU32(sidebar_zone_input_);
        uint32_t mid = ParseU32(sidebar_map_input_);
        if (zid == 0) { ShowToast("Enter Zone ID first", "error"); return; }
        StartLoadZone(zid, mid);
        return;
    }
    if (action == "pick-db-zone") {
        uint32_t zid = ParseU32(el->GetAttribute<Rml::String>("data-zone", "0"));
        if (zid > 0) StartLoadZone(zid, 0);
        return;
    }
    if (action == "open-recent") {
        uint32_t zid = ParseU32(el->GetAttribute<Rml::String>("data-zone", "0"));
        uint32_t mid = ParseU32(el->GetAttribute<Rml::String>("data-map", "0"));
        if (db_connected_) {
            StartLoadZone(zid, mid);
        } else {
            ws_ = ZoneWorkspace{};
            ws_.zone_id = zid;
            ws_.map_id = mid;
            has_workspace_ = true;
            active_tab_ = ActiveTab::Phases;
            RenderAll();
        }
        return;
    }
    if (action == "load-sample-gilneas") { OpenSampleGilneas(); return; }

    if (action == "create-new-zone") {
        uint32_t zid = ParseU32(new_zone_id_input_);
        if (zid == 0) { ShowToast("Enter valid Zone ID", "error"); return; }
        ws_ = ZoneWorkspace{};
        ws_.zone_id = zid;
        ws_.map_id = ParseU32(new_zone_map_input_);
        has_workspace_ = true;
        active_tab_ = ActiveTab::Phases;
        active_modal_ = ActiveModal::None;
        AddPhaseDefinition();
        RenderAll();
        return;
    }

    if (action == "close-ws") {
        has_workspace_ = false;
        cond_popup_open_ = false;
        RenderAll();
        return;
    }

    if (action == "tab") {
        int t = static_cast<int>(ParseU32(el->GetAttribute<Rml::String>("data-tab", "0")));
        active_tab_ = static_cast<ActiveTab>(t);
        RenderTopbar();
        RenderContent();
        return;
    }

    if (action == "import-pick-file") {
        std::string path = OpenFileDialogSql();
        if (!path.empty()) {
            std::string content, err;
            if (ReadTextFileUtf8(path, content, err)) {
                import_sql_text_ = content;
                RenderModal();
            } else {
                ShowToast(err, "error");
            }
        }
        return;
    }
    if (action == "import-run") {
        ImportSqlFromText(import_sql_text_);
        return;
    }
    if (action == "export-sql") { ExportSqlToFile(); return; }
    if (action == "copy-sql") { CopySqlToClipboard(); return; }
    if (action == "save-db") { StartApplyToDb(); return; }

    // Phases tab actions
    if (action == "add-phase") { AddPhaseDefinition(); RenderAll(); return; }
    if (action == "renumber-phases") { RenumberPhaseEntries(); RenderAll(); return; }
    if (action == "toggle-phase") {
        uint16_t entry = static_cast<uint16_t>(ParseU32(el->GetAttribute<Rml::String>("data-entry", "0")));
        if (collapsed_phases_.count(entry)) collapsed_phases_.erase(entry);
        else collapsed_phases_.insert(entry);
        RenderPhasesTab();
        return;
    }
    if (action == "move-phase") {
        size_t pi = static_cast<size_t>(ParseU32(el->GetAttribute<Rml::String>("data-pidx", "0")));
        int dir = static_cast<int>(ParseI64(el->GetAttribute<Rml::String>("data-dir", "0")));
        MovePhase(pi, dir);
        RenderPhasesTab();
        return;
    }
    if (action == "dup-phase") {
        DuplicatePhase(static_cast<size_t>(ParseU32(el->GetAttribute<Rml::String>("data-pidx", "0"))));
        RenderAll();
        return;
    }
    if (action == "del-phase") {
        DeletePhase(static_cast<size_t>(ParseU32(el->GetAttribute<Rml::String>("data-pidx", "0"))));
        RenderAll();
        return;
    }
    if (action == "toggle-pflag") {
        size_t pi = static_cast<size_t>(ParseU32(el->GetAttribute<Rml::String>("data-pidx", "0")));
        uint8_t bit = static_cast<uint8_t>(ParseU32(el->GetAttribute<Rml::String>("data-bit", "0")));
        if (pi < ws_.phase_defs.size()) {
            ws_.phase_defs[pi].flags ^= bit;
            RenderPhasesTab();
        }
        return;
    }

    // Presets & Conditions
    if (action == "preset") {
        size_t pi = static_cast<size_t>(ParseU32(el->GetAttribute<Rml::String>("data-pidx", "0")));
        int32_t stype = static_cast<int32_t>(ParseI64(el->GetAttribute<Rml::String>("data-stype", "23")));
        int32_t entry = static_cast<int32_t>(ParseI64(el->GetAttribute<Rml::String>("data-entry", "1")));
        std::string kind = el->GetAttribute<Rml::String>("data-kind", "");
        ApplyPreset(pi, stype, entry, 0, kind);
        return;
    }
    if (action == "add-cond") {
        int32_t stype = static_cast<int32_t>(ParseI64(el->GetAttribute<Rml::String>("data-stype", "23")));
        int32_t entry = static_cast<int32_t>(ParseI64(el->GetAttribute<Rml::String>("data-entry", "1")));
        uint32_t eg = ParseU32(el->GetAttribute<Rml::String>("data-eg", "0"));
        uint32_t sg = (stype == 23) ? ws_.zone_id : 0;
        AddCondition(stype, sg, entry, eg);
        RenderAll();
        return;
    }
    if (action == "add-tcond") {
        int32_t entry = static_cast<int32_t>(ParseI64(new_terrain_cond_entry_, 0));
        if (entry == 0 && !ws_.terrain_defaults.empty()) entry = static_cast<int32_t>(ws_.terrain_defaults[0].terrain_swap_map);
        AddCondition(35, 0, entry, 0);
        RenderAll();
        return;
    }
    if (action == "del-cond") {
        int32_t stype = static_cast<int32_t>(ParseI64(el->GetAttribute<Rml::String>("data-stype", "23")));
        size_t ci = static_cast<size_t>(ParseU32(el->GetAttribute<Rml::String>("data-cidx", "0")));
        auto& vec = CondVecForType(stype);
        if (ci < vec.size()) {
            vec.erase(vec.begin() + static_cast<ptrdiff_t>(ci));
            RenderAll();
        }
        return;
    }
    if (action == "toggle-cneg") {
        int32_t stype = static_cast<int32_t>(ParseI64(el->GetAttribute<Rml::String>("data-stype", "23")));
        size_t ci = static_cast<size_t>(ParseU32(el->GetAttribute<Rml::String>("data-cidx", "0")));
        auto& vec = CondVecForType(stype);
        if (ci < vec.size()) {
            vec[ci].negative = !vec[ci].negative;
            RenderContent();
        }
        return;
    }
    if (action == "open-cond-popup") {
        cond_popup_source_type_ = static_cast<int32_t>(ParseI64(el->GetAttribute<Rml::String>("data-stype", "23")));
        cond_popup_index_ = static_cast<size_t>(ParseU32(el->GetAttribute<Rml::String>("data-cidx", "0")));
        cond_popup_filter_.clear();
        cond_popup_open_ = true;
        auto box = el->GetAbsoluteOffset(Rml::BoxArea::Border);
        cond_popup_x_ = std::max(40.0f, std::min(box.x, 860.0f));
        cond_popup_y_ = std::max(60.0f, std::min(box.y + el->GetBox().GetSize().y + 4.0f, 440.0f));
        RenderPopup();
        return;
    }
    if (action == "pick-cond") {
        int32_t val = static_cast<int32_t>(ParseI64(el->GetAttribute<Rml::String>("data-val", "0")));
        auto& vec = CondVecForType(cond_popup_source_type_);
        if (cond_popup_index_ < vec.size()) {
            vec[cond_popup_index_].condition_type = val;
        }
        cond_popup_open_ = false;
        RenderPopup();
        RenderContent();
        return;
    }

    // Quest Range modal
    if (action == "open-quest-range") {
        qr_source_type_ = static_cast<int32_t>(ParseI64(el->GetAttribute<Rml::String>("data-stype", "23")));
        qr_source_entry_ = static_cast<int32_t>(ParseI64(el->GetAttribute<Rml::String>("data-entry", "1")));
        qr_else_group_ = 0;
        if (qr_source_type_ == 35 && qr_source_entry_ == 0 && !ws_.terrain_defaults.empty()) {
            qr_source_entry_ = static_cast<int32_t>(ws_.terrain_defaults[0].terrain_swap_map);
        }
        active_modal_ = ActiveModal::QuestRange;
        RenderModal();
        return;
    }
    if (action == "toggle-qr-mode") {
        qr_start_rewarded_ = !qr_start_rewarded_;
        RenderModal();
        return;
    }
    if (action == "apply-quest-range") {
        uint32_t sq = ParseU32(qr_start_quest_);
        uint32_t eq = ParseU32(qr_end_quest_);
        if (sq == 0 && eq == 0) { ShowToast("Enter Start/End Quest IDs", "error"); return; }
        uint32_t sg = (qr_source_type_ == 23) ? ws_.zone_id : 0;
        auto pair_conds = MakeQuestRange(qr_source_type_, sg, qr_source_entry_, qr_else_group_, sq, eq, qr_start_rewarded_);
        auto& vec = CondVecForType(qr_source_type_);
        for (auto& c : pair_conds) vec.push_back(std::move(c));
        active_modal_ = ActiveModal::None;
        RenderAll();
        return;
    }

    // phase_area & terrain defaults / worldmap
    if (action == "add-phase-area") {
        uint32_t aid = ParseU32(new_phase_area_area_, ws_.zone_id);
        uint32_t pid = ParseU32(new_phase_area_phase_);
        if (aid > 0 && pid > 0) {
            ws_.phase_areas.push_back({aid, pid, false});
            RenderPhasesTab();
        }
        return;
    }
    if (action == "toggle-pa-del") {
        size_t i = static_cast<size_t>(ParseU32(el->GetAttribute<Rml::String>("data-idx", "0")));
        if (i < ws_.phase_areas.size()) {
            ws_.phase_areas[i].marked_delete = !ws_.phase_areas[i].marked_delete;
            RenderPhasesTab();
        }
        return;
    }
    if (action == "rm-pa") {
        size_t i = static_cast<size_t>(ParseU32(el->GetAttribute<Rml::String>("data-idx", "0")));
        if (i < ws_.phase_areas.size()) {
            ws_.phase_areas.erase(ws_.phase_areas.begin() + static_cast<ptrdiff_t>(i));
            RenderPhasesTab();
        }
        return;
    }
    if (action == "add-td") {
        uint32_t mid = ParseU32(new_terrain_map_, ws_.map_id);
        uint32_t sw = ParseU32(new_terrain_swap_);
        if (sw > 0) {
            ws_.terrain_defaults.push_back({mid, sw});
            RenderAll();
        }
        return;
    }
    if (action == "del-td") {
        size_t i = static_cast<size_t>(ParseU32(el->GetAttribute<Rml::String>("data-idx", "0")));
        if (i < ws_.terrain_defaults.size()) {
            ws_.terrain_defaults.erase(ws_.terrain_defaults.begin() + static_cast<ptrdiff_t>(i));
            RenderAll();
        }
        return;
    }
    if (action == "add-wm") {
        uint32_t sw = ParseU32(new_wm_swap_);
        uint32_t wa = ParseU32(new_wm_area_);
        if (sw > 0 && wa > 0) {
            ws_.terrain_worldmaps.push_back({sw, wa});
            RenderTerrainTab();
        }
        return;
    }
    if (action == "del-wm") {
        size_t i = static_cast<size_t>(ParseU32(el->GetAttribute<Rml::String>("data-idx", "0")));
        if (i < ws_.terrain_worldmaps.size()) {
            ws_.terrain_worldmaps.erase(ws_.terrain_worldmaps.begin() + static_cast<ptrdiff_t>(i));
            RenderTerrainTab();
        }
        return;
    }

    // Spawns
    if (action == "load-spawns-all" || action == "load-spawns-legacy") {
        uint32_t mid = ParseU32(spawn_load_map_id_, ws_.map_id);
        if (mid == 0) { ShowToast("Enter Map ID to load spawns", "error"); return; }
        StartLoadSpawns(mid, action == "load-spawns-legacy");
        return;
    }
    if (action == "sp-filter") {
        spawn_filter_ = static_cast<SpawnFilter>(ParseU32(el->GetAttribute<Rml::String>("data-f", "0")));
        RenderSpawnsTab();
        return;
    }
    if (action == "sp-toggle") {
        size_t idx = static_cast<size_t>(ParseU32(el->GetAttribute<Rml::String>("data-sidx", "0")));
        if (idx < ws_.spawns.size()) {
            uint64_t k = SpawnKey(ws_.spawns[idx]);
            if (selected_spawn_keys_.count(k)) selected_spawn_keys_.erase(k);
            else selected_spawn_keys_.insert(k);
            RenderSpawnsTab();
        }
        return;
    }
    if (action == "sp-sel-all") {
        for (size_t idx : FilteredSpawnIndices()) selected_spawn_keys_.insert(SpawnKey(ws_.spawns[idx]));
        RenderSpawnsTab();
        return;
    }
    if (action == "sp-desel-all") {
        selected_spawn_keys_.clear();
        RenderSpawnsTab();
        return;
    }
    if (action == "sp-apply-selected") {
        ApplyPhaseToSelectedSpawns(bulk_spawn_phase_id_);
        RenderSpawnsTab();
        return;
    }
    if (action == "sp-clear-mask") {
        ClearLegacyMaskOnSelectedSpawns();
        RenderSpawnsTab();
        return;
    }
    if (action == "sp-map-mask") {
        uint32_t m = ParseU32(map_mask_src_);
        if (m == 0) { ShowToast("Invalid phaseMask", "error"); return; }
        MapMaskToPhaseId(m, map_mask_dst_);
        RenderSpawnsTab();
        return;
    }

    // Audit Quick Fix
    if (action == "quick-fix") {
        std::string fix = el->GetAttribute<Rml::String>("data-fix", "");
        uint16_t fe = static_cast<uint16_t>(ParseU32(el->GetAttribute<Rml::String>("data-entry", "0")));
        ApplyQuickFix(fix, fe);
        RenderAll();
        return;
    }

    // SQL Export Options
    if (action == "sql-opt") {
        std::string opt = el->GetAttribute<Rml::String>("data-opt", "");
        if (opt == "phases") ws_.include_phases_in_sql = !ws_.include_phases_in_sql;
        else if (opt == "terrain") ws_.include_terrain_in_sql = !ws_.include_terrain_in_sql;
        else if (opt == "pa") ws_.include_phase_area_in_sql = !ws_.include_phase_area_in_sql;
        else if (opt == "spawns") ws_.include_spawns_in_sql = !ws_.include_spawns_in_sql;
        else if (opt == "cleanup") ws_.include_catchall_phasemask_cleanup = !ws_.include_catchall_phasemask_cleanup;
        RenderSqlTab();
        return;
    }
}

void PhaserController::HandleChange(Rml::Element* target, const Rml::Event&) {
    Rml::String input_id;
    Rml::Element* el = FindAncestorWithAttr(target, "data-input", input_id);
    if (!el) return;
    auto* ctrl = rmlui_dynamic_cast<Rml::ElementFormControl*>(el);
    if (!ctrl) return;
    std::string val = ctrl->GetValue();

    if (input_id == "sb-zone") { sidebar_zone_input_ = val; return; }
    if (input_id == "sb-map") { sidebar_map_input_ = val; return; }
    if (input_id == "zone-filter") { zone_filter_ = val; RenderSidebar(); return; }
    if (input_id == "popup-filter") { cond_popup_filter_ = val; RenderPopup(); return; }

    if (input_id == "db-host") { db_draft_.host = val; return; }
    if (input_id == "db-port") { db_draft_.port = static_cast<uint16_t>(ParseU32(val, 3306)); return; }
    if (input_id == "db-user") { db_draft_.user = val; return; }
    if (input_id == "db-pass") { db_draft_.password = val; return; }
    if (input_id == "db-name") { db_draft_.database = val; return; }

    if (input_id == "import-sql") { import_sql_text_ = val; return; }
    if (input_id == "nz-zone") { new_zone_id_input_ = val; return; }
    if (input_id == "nz-map") { new_zone_map_input_ = val; return; }
    if (input_id == "qr-start") { qr_start_quest_ = val; return; }
    if (input_id == "qr-end") { qr_end_quest_ = val; return; }

    if (input_id == "pa-new-area") { new_phase_area_area_ = val; return; }
    if (input_id == "pa-new-phase") { new_phase_area_phase_ = val; return; }
    if (input_id == "td-new-map") { new_terrain_map_ = val; return; }
    if (input_id == "td-new-swap") { new_terrain_swap_ = val; return; }
    if (input_id == "wm-new-swap") { new_wm_swap_ = val; return; }
    if (input_id == "wm-new-area") { new_wm_area_ = val; return; }
    if (input_id == "tc-new-entry") { new_terrain_cond_entry_ = val; return; }

    if (input_id == "sp-load-map") { spawn_load_map_id_ = val; return; }
    if (input_id == "sp-search") { spawn_search_ = val; RenderSpawnsTab(); return; }
    if (input_id == "sp-bulk-phase") { bulk_spawn_phase_id_ = val; return; }
    if (input_id == "sp-map-src") { map_mask_src_ = val; return; }
    if (input_id == "sp-map-dst") { map_mask_dst_ = val; return; }
    if (input_id == "sp-phaseid") {
        size_t idx = static_cast<size_t>(ParseU32(el->GetAttribute<Rml::String>("data-sidx", "0")));
        if (idx < ws_.spawns.size()) ws_.spawns[idx].phase_id = val;
        return;
    }

    if (input_id == "preset-id") {
        int key = static_cast<int>(ParseI64(el->GetAttribute<Rml::String>("data-key", "0")));
        preset_num_inputs_[key] = val;
        return;
    }

    // Phase Definition fields
    if (input_id.rfind("p-", 0) == 0) {
        size_t pi = static_cast<size_t>(ParseU32(el->GetAttribute<Rml::String>("data-pidx", "0")));
        if (pi >= ws_.phase_defs.size()) return;
        auto& p = ws_.phase_defs[pi];
        if (input_id == "p-entry") {
            uint16_t old_e = p.entry;
            uint16_t new_e = static_cast<uint16_t>(ParseU32(val, old_e));
            p.entry = new_e;
            for (auto& c : ws_.phase_conds) {
                if (c.source_entry == static_cast<int32_t>(old_e)) c.source_entry = static_cast<int32_t>(new_e);
            }
        } else if (input_id == "p-phaseid") { p.phase_id = val; }
        else if (input_id == "p-uiwm") { p.ui_world_map_area_id = static_cast<uint16_t>(ParseU32(val)); }
        else if (input_id == "p-comment") { p.comment = val; }
        else if (input_id == "p-mask") { p.phasemask = ParseU64(val); }
        else if (input_id == "p-preload") { p.preload_map_id = static_cast<uint16_t>(ParseU32(val)); }
        else if (input_id == "p-visible") { p.visible_map_id = static_cast<uint16_t>(ParseU32(val)); }
        return;
    }

    // Condition fields
    if (input_id.rfind("c-", 0) == 0) {
        int32_t stype = static_cast<int32_t>(ParseI64(el->GetAttribute<Rml::String>("data-stype", "23")));
        size_t ci = static_cast<size_t>(ParseU32(el->GetAttribute<Rml::String>("data-cidx", "0")));
        auto& vec = CondVecForType(stype);
        if (ci >= vec.size()) return;
        auto& c = vec[ci];
        if (input_id == "c-entry") c.source_entry = static_cast<int32_t>(ParseI64(val));
        else if (input_id == "c-eg") c.else_group = ParseU32(val);
        else if (input_id == "c-v1") c.val1 = ParseU32(val);
        else if (input_id == "c-v2") c.val2 = ParseU32(val);
        else if (input_id == "c-v3") c.val3 = ParseU32(val);
        else if (input_id == "c-cmt") c.comment = val;
        return;
    }
}

void PhaserController::AddPhaseDefinition() {
    uint16_t next_entry = 1;
    for (const auto& p : ws_.phase_defs) {
        if (p.entry >= next_entry) next_entry = static_cast<uint16_t>(p.entry + 1);
    }
    PhaseDefinitionRow row;
    row.zone_id = ws_.zone_id;
    row.entry = next_entry;
    row.flags = PHASE_FLAG_OVERWRITE_EXISTING;
    row.comment = "New Phase " + std::to_string(next_entry);
    ws_.phase_defs.push_back(std::move(row));
}

void PhaserController::RenumberPhaseEntries() {
    std::map<int32_t, int32_t> remap;
    for (size_t i = 0; i < ws_.phase_defs.size(); ++i) {
        uint16_t old_e = ws_.phase_defs[i].entry;
        uint16_t new_e = static_cast<uint16_t>(i + 1);
        remap[old_e] = new_e;
        ws_.phase_defs[i].entry = new_e;
    }
    for (auto& c : ws_.phase_conds) {
        auto it = remap.find(c.source_entry);
        if (it != remap.end()) c.source_entry = it->second;
    }
    ShowToast("Renumbered entries 1.." + std::to_string(ws_.phase_defs.size()), "success");
}

void PhaserController::DuplicatePhase(size_t phase_idx) {
    if (phase_idx >= ws_.phase_defs.size()) return;
    uint16_t orig_entry = ws_.phase_defs[phase_idx].entry;
    uint16_t next_entry = 1;
    for (const auto& p : ws_.phase_defs) {
        if (p.entry >= next_entry) next_entry = static_cast<uint16_t>(p.entry + 1);
    }
    PhaseDefinitionRow copy = ws_.phase_defs[phase_idx];
    copy.entry = next_entry;
    ws_.phase_defs.insert(ws_.phase_defs.begin() + static_cast<ptrdiff_t>(phase_idx + 1), copy);

    std::vector<ConditionRow> cloned;
    for (const auto& c : ws_.phase_conds) {
        if (c.source_entry == static_cast<int32_t>(orig_entry)) {
            ConditionRow cc = c;
            cc.source_entry = next_entry;
            cloned.push_back(std::move(cc));
        }
    }
    for (auto& cc : cloned) ws_.phase_conds.push_back(std::move(cc));
}

void PhaserController::MovePhase(size_t phase_idx, int delta) {
    if (phase_idx >= ws_.phase_defs.size()) return;
    ptrdiff_t target = static_cast<ptrdiff_t>(phase_idx) + delta;
    if (target < 0 || static_cast<size_t>(target) >= ws_.phase_defs.size()) return;
    std::swap(ws_.phase_defs[phase_idx], ws_.phase_defs[static_cast<size_t>(target)]);
}

void PhaserController::DeletePhase(size_t phase_idx) {
    if (phase_idx >= ws_.phase_defs.size()) return;
    int32_t entry = ws_.phase_defs[phase_idx].entry;
    ws_.phase_defs.erase(ws_.phase_defs.begin() + static_cast<ptrdiff_t>(phase_idx));
    ws_.phase_conds.erase(
        std::remove_if(ws_.phase_conds.begin(), ws_.phase_conds.end(),
            [entry](const ConditionRow& c) { return c.source_entry == entry; }),
        ws_.phase_conds.end());
}

void PhaserController::AddCondition(int32_t source_type, uint32_t source_group, int32_t source_entry, uint32_t else_group) {
    ConditionRow c;
    c.source_type = source_type;
    c.source_group = source_group;
    c.source_entry = source_entry;
    c.else_group = else_group;
    c.condition_type = 8; // QUESTREWARDED default
    CondVecForType(source_type).push_back(std::move(c));
}

void PhaserController::ApplyPreset(size_t, int32_t source_type, int32_t source_entry, uint32_t else_group, const std::string& preset_kind) {
    uint32_t id = ParseU32(preset_num_inputs_[source_entry], 0);
    if (id == 0) {
        ShowToast("Enter Quest/Spell/Level ID in the Quick Gate field first", "error");
        return;
    }
    uint32_t sg = (source_type == 23) ? ws_.zone_id : 0;
    auto& vec = CondVecForType(source_type);

    if (preset_kind == "no_status") vec.push_back(MakeQuestNoStatus(source_type, sg, source_entry, else_group, id));
    else if (preset_kind == "has_status") vec.push_back(MakeQuestHasStatus(source_type, sg, source_entry, else_group, id));
    else if (preset_kind == "taken") vec.push_back(MakeQuestTaken(source_type, sg, source_entry, else_group, id));
    else if (preset_kind == "rewarded") vec.push_back(MakeQuestRewarded(source_type, sg, source_entry, else_group, id));
    else if (preset_kind == "not_rewarded") vec.push_back(MakeQuestNotRewarded(source_type, sg, source_entry, else_group, id));
    else if (preset_kind == "aura") vec.push_back(MakeAuraGate(source_type, sg, source_entry, else_group, id, false));
    else if (preset_kind == "level") vec.push_back(MakeLevelMin(source_type, sg, source_entry, else_group, id));

    RenderAll();
}

void PhaserController::ApplyQuickFix(const std::string& action, uint16_t fix_entry) {
    if (action == "fix-flag-conflict") {
        for (auto& p : ws_.phase_defs) {
            if (p.entry == fix_entry) p.flags &= static_cast<uint8_t>(~PHASE_FLAG_NEGATE_PHASE);
        }
    } else if (action == "fix-clear-legacy-terrain") {
        for (auto& p : ws_.phase_defs) {
            if (p.entry == fix_entry) { p.preload_map_id = 0; p.visible_map_id = 0; }
        }
    } else if (action == "fix-mark-phase-area-del") {
        for (auto& pa : ws_.phase_areas) {
            pa.marked_delete = true;
        }
    } else if (action == "fix-clear-legacy-masks") {
        for (auto& s : ws_.spawns) {
            if (s.phase_mask > 1) s.phase_mask = 1;
        }
    }
}

void PhaserController::ApplyPhaseToSelectedSpawns(const std::string& phase_id) {
    if (selected_spawn_keys_.empty()) {
        ShowToast("Select at least one spawn", "error");
        return;
    }
    size_t n = 0;
    for (auto& s : ws_.spawns) {
        if (selected_spawn_keys_.count(SpawnKey(s))) {
            s.phase_id = phase_id;
            ++n;
        }
    }
    ShowToast("Updated PhaseId on " + std::to_string(n) + " spawns", "success");
}

void PhaserController::ClearLegacyMaskOnSelectedSpawns() {
    size_t n = 0;
    for (auto& s : ws_.spawns) {
        if ((selected_spawn_keys_.empty() || selected_spawn_keys_.count(SpawnKey(s))) && s.phase_mask > 1) {
            s.phase_mask = 1;
            ++n;
        }
    }
    ShowToast("Reset phaseMask=1 on " + std::to_string(n) + " spawns", "success");
}

void PhaserController::MapMaskToPhaseId(uint32_t mask, const std::string& phase_id) {
    size_t n = 0;
    for (auto& s : ws_.spawns) {
        if (s.phase_mask == mask) {
            s.phase_id = phase_id;
            s.phase_mask = 1;
            ++n;
        }
    }
    ShowToast("Migrated " + std::to_string(n) + " spawns from mask " + std::to_string(mask) + " to PhaseId " + phase_id, "success");
}

void PhaserController::ExportSqlToFile() {
    std::string def_name = "world_phase_zone_" + std::to_string(ws_.zone_id) + ".sql";
    std::string path = SaveFileDialogSql(def_name);
    if (path.empty()) return;
    std::string err;
    if (WriteTextFileUtf8(path, GenerateWorkspaceSql(ws_, true), err)) {
        ShowToast("Exported SQL to " + path, "success");
    } else {
        ShowToast(err, "error");
    }
}

void PhaserController::CopySqlToClipboard() {
    if (SetClipboardTextUtf8(GenerateWorkspaceSql(ws_, true))) {
        ShowToast(T("copied"), "success");
    }
}

void PhaserController::ImportSqlFromFile() {
    std::string path = OpenFileDialogSql();
    if (path.empty()) return;
    std::string content, err;
    if (!ReadTextFileUtf8(path, content, err)) {
        ShowToast(err, "error");
        return;
    }
    ImportSqlFromText(content);
}

void PhaserController::ImportSqlFromText(const std::string& sql) {
    ZoneWorkspace parsed = ParsePhasingSql(sql);
    if (parsed.phase_defs.empty() && parsed.terrain_defaults.empty() && parsed.terrain_conds.empty() && parsed.phase_areas.empty()) {
        ShowToast("No phasing rows parsed from SQL", "error");
        return;
    }
    ws_ = std::move(parsed);
    has_workspace_ = true;
    active_tab_ = ActiveTab::Phases;
    active_modal_ = ActiveModal::None;
    collapsed_phases_.clear();
    selected_spawn_keys_.clear();
    storage_.SaveRecentZone(ws_);
    recent_zones_ = storage_.LoadRecentZones();
    ShowToast("Imported Zone " + std::to_string(ws_.zone_id), "success");
    RenderAll();
}

void PhaserController::OpenSampleGilneas() {
    const std::string sample =
        "DELETE FROM `phase_definitions` WHERE `zoneId` = 4714;\n"
        "INSERT INTO `phase_definitions` (`zoneId`, `entry`, `phasemask`, `phaseId`, `flags`, `comment`) VALUES\n"
        "(4714, 1, 0, '170', 1, 'Gilneas - Phase 1'),\n"
        "(4714, 2, 0, '171', 1, 'Gilneas - Phase 2 (Evacuate Merchant Square)');\n"
        "DELETE FROM `conditions` WHERE `SourceTypeOrReferenceId` = 23 AND `SourceGroup` = 4714;\n"
        "INSERT INTO `conditions` (`SourceTypeOrReferenceId`, `SourceGroup`, `SourceEntry`, `SourceId`, `ElseGroup`, `ConditionTypeOrReference`, `ConditionTarget`, `ConditionValue1`, `ConditionValue2`, `ConditionValue3`, `NegativeCondition`, `ErrorTextId`, `ScriptName`, `Comment`) VALUES\n"
        "(23, 4714, 1, 0, 0, 14, 0, 14098, 0, 0, 0, 0, '', 'Phase 1 until Quest 14098 taken'),\n"
        "(23, 4714, 2, 0, 0, 8, 0, 14098, 0, 0, 0, 0, '', 'Quest 14098 rewarded'),\n"
        "(23, 4714, 2, 0, 0, 8, 0, 14154, 0, 0, 1, 0, '', 'Before Quest 14154 rewarded');\n";
    ImportSqlFromText(sample);
}

void PhaserController::StartTestDbConnection() {
    if (pending_db_test_) return;
    db_busy_ = true;
    db_modal_status_ = "Testing...";
    RenderModal();
    DbConfig cfg = db_draft_;
    pending_db_test_ = true;
    fut_db_test_ = std::async(std::launch::async, [this, cfg]() {
        DbOpResult r;
        r.ok = db_.TestConnection(cfg, r.msg);
        return r;
    });
}

void PhaserController::StartConnectDb() {
    if (pending_db_connect_) return;
    db_busy_ = true;
    DbConfig cfg = db_draft_;
    pending_db_connect_ = true;
    fut_db_connect_ = std::async(std::launch::async, [this, cfg]() {
        DbOpResult r;
        r.ok = db_.Connect(cfg, r.msg);
        return r;
    });
}

void PhaserController::StartFetchZoneOverview() {
    if (!db_connected_ || pending_overview_) return;
    pending_overview_ = true;
    fut_overview_ = std::async(std::launch::async, [this]() {
        OverviewResult r;
        r.ok = db_.FetchZoneOverview(r.zones, r.err);
        return r;
    });
}

void PhaserController::StartLoadZone(uint32_t zone_id, uint32_t map_id) {
    if (!db_connected_) {
        ShowToast("Connect to MySQL DB first (or Import .sql)", "error");
        return;
    }
    if (pending_workspace_) return;
    pending_workspace_ = true;
    fut_workspace_ = std::async(std::launch::async, [this, zone_id, map_id]() {
        WorkspaceLoadResult r;
        r.ok = db_.LoadZoneWorkspace(zone_id, map_id, r.ws, r.err);
        return r;
    });
}

void PhaserController::StartLoadSpawns(uint32_t map_id, bool legacy_only) {
    if (!db_connected_) {
        ShowToast("Connect to MySQL DB first", "error");
        return;
    }
    if (pending_spawns_) return;
    pending_spawns_ = true;
    fut_spawns_ = std::async(std::launch::async, [this, map_id, legacy_only]() {
        SpawnsLoadResult r;
        r.map_id = map_id;
        r.ok = db_.LoadSpawnsByMap(map_id, legacy_only, r.spawns, r.err);
        return r;
    });
}

void PhaserController::StartApplyToDb() {
    if (!db_connected_ || pending_db_apply_) return;
    ZoneWorkspace snap = ws_;
    pending_db_apply_ = true;
    fut_db_apply_ = std::async(std::launch::async, [this, snap]() {
        DbOpResult r;
        r.ok = db_.ApplyWorkspaceToDb(snap, r.msg);
        return r;
    });
}

void PhaserController::RunSmokeExercise() {
    OpenSampleGilneas();
    context_->Update();

    // Exercise all 5 tabs
    for (int t = 0; t <= 4; ++t) {
        active_tab_ = static_cast<ActiveTab>(t);
        RenderTopbar();
        RenderContent();
        context_->Update();
    }

    // Exercise Quest Range Modal & Condition Popup
    active_tab_ = ActiveTab::Phases;
    qr_source_type_ = 23;
    qr_source_entry_ = 1;
    qr_start_quest_ = "14098";
    qr_end_quest_ = "14154";
    active_modal_ = ActiveModal::QuestRange;
    RenderModal();
    context_->Update();

    active_modal_ = ActiveModal::None;
    RenderModal();
    cond_popup_open_ = true;
    cond_popup_source_type_ = 23;
    cond_popup_index_ = 0;
    RenderPopup();
    context_->Update();
    cond_popup_open_ = false;
    RenderPopup();

    // Exercise Light theme + HU language
    settings_.theme = Theme::Light;
    settings_.lang = Lang::Hu;
    ApplyThemeClass();
    RenderAll();
    context_->Update();

    settings_.theme = Theme::Dark;
    settings_.lang = Lang::En;
    ApplyThemeClass();
    RenderAll();
    context_->Update();
}

} // namespace phaser
