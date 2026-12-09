#include "PhaserController.h"
#include "../core/I18n.h"
#include "../core/PhaseMetadata.h"
#include "../core/PhasePresets.h"
#include "../core/PhaseSqlGenerator.h"
#include "../platform/WinPlatform.h"

#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/ElementDocument.h>
#include <RmlUi/Core/Elements/ElementFormControl.h>
#include <SDL.h>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdlib>
#include <filesystem>
#include <iomanip>
#include <map>
#include <sstream>
#include <unordered_set>

namespace phaser {

namespace {

std::string ToLower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

int ParseInt(const std::string& s, int def = 0) {
    if (s.empty()) return def;
    char* end = nullptr;
    long v = std::strtol(s.c_str(), &end, 10);
    return (end == s.c_str()) ? def : static_cast<int>(v);
}

uint32_t ParseU32(const std::string& s, uint32_t def = 0) {
    if (s.empty()) return def;
    char* end = nullptr;
    unsigned long v = std::strtoul(s.c_str(), &end, 10);
    return (end == s.c_str()) ? def : static_cast<uint32_t>(v);
}

uint64_t ParseU64(const std::string& s, uint64_t def = 0) {
    if (s.empty()) return def;
    char* end = nullptr;
    unsigned long long v = std::strtoull(s.c_str(), &end, 10);
    return (end == s.c_str()) ? def : static_cast<uint64_t>(v);
}

float ParseFloat(const std::string& s, float def = 0.0f) {
    if (s.empty()) return def;
    char* end = nullptr;
    float v = std::strtof(s.c_str(), &end);
    return (end == s.c_str()) ? def : v;
}

Rml::Element* FindAncestorWithAttr(Rml::Element* el, const char* attr, Rml::String& out_val) {
    while (el) {
        if (el->HasAttribute(attr)) {
            out_val = el->GetAttribute<Rml::String>(attr, "");
            return el;
        }
        el = el->GetParentNode();
    }
    return nullptr;
}

void GetElementScreenRect(Rml::Element* el, int& out_x, int& out_y, int& out_bottom) {
    auto pos = el->GetAbsoluteOffset(Rml::BoxArea::Border);
    auto sz = el->GetBox().GetSize(Rml::BoxArea::Border);
    out_x = static_cast<int>(pos.x);
    out_y = static_cast<int>(pos.y);
    out_bottom = static_cast<int>(pos.y + sz.y);
}

} // namespace

struct PhaserController::DomListener : public Rml::EventListener {
    PhaserController* owner = nullptr;
    explicit DomListener(PhaserController* o) : owner(o) {}
    void ProcessEvent(Rml::Event& ev) override {
        if (owner) owner->OnDomEvent(ev);
    }
};

PhaserController::PhaserController(Rml::Context* context, std::string ui_root)
    : context_(context), ui_root_(std::move(ui_root)), storage_(GetAppDataDir()) {
    listener_ = std::make_unique<DomListener>(this);
    settings_ = storage_.LoadSettings();
    modal_db_ = settings_.db;
    phase_names_ = storage_.LoadPhaseNames();
    // Seed a helpful starter row so SQL studio works immediately
    spawn_batches_.push_back(SpawnPhaseBatch{});
}

PhaserController::~PhaserController() {
    if (doc_) {
        if (auto* body = doc_->GetElementById("app-body")) {
            body->RemoveEventListener(Rml::EventId::Click, listener_.get());
            body->RemoveEventListener(Rml::EventId::Change, listener_.get());
            body->RemoveEventListener(Rml::EventId::Keydown, listener_.get());
        }
        doc_->Close();
        doc_ = nullptr;
    }
}

std::string PhaserController::T(const std::string& key) const {
    return Tr(settings_.lang, key);
}

bool PhaserController::Initialize() {
    std::string rml_path = (std::filesystem::path(ui_root_) / "main.rml").string();
    doc_ = context_->LoadDocument(rml_path);
    if (!doc_) return false;

    if (auto* body = doc_->GetElementById("app-body")) {
        body->AddEventListener(Rml::EventId::Click, listener_.get());
        body->AddEventListener(Rml::EventId::Change, listener_.get());
        body->AddEventListener(Rml::EventId::Keydown, listener_.get());
    }
    ApplyBodyThemeClass();
    RenderAll();
    doc_->Show();
    return true;
}

void PhaserController::Tick() {
    std::vector<std::function<void()>> ready;
    for (auto it = pending_tasks_.begin(); it != pending_tasks_.end();) {
        if (it->wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            ready.push_back(it->get());
            it = pending_tasks_.erase(it);
        } else {
            ++it;
        }
    }
    for (auto& cb : ready) if (cb) cb();
    if (!toast_msg_.empty() && std::chrono::steady_clock::now() >= toast_until_) {
        toast_msg_.clear();
        RenderToast();
    }
}

bool PhaserController::HandleGlobalKey(int sdl_keycode, bool ctrl) {
    if (sdl_keycode == SDLK_ESCAPE) {
        if (active_popup_ != PopupType::None) { active_popup_ = PopupType::None; RenderPopup(); return true; }
        if (active_modal_ != ModalType::None) { active_modal_ = ModalType::None; RenderModal(); return true; }
    }
    if (ctrl && sdl_keycode == SDLK_e) {
        ExportSqlToFile();
        return true;
    }
    return false;
}

void PhaserController::RunAsyncDb(std::function<std::function<void()>()> work) {
    pending_tasks_.push_back(std::async(std::launch::async, std::move(work)));
}

void PhaserController::ShowToast(const std::string& msg, const std::string& kind) {
    toast_msg_ = msg;
    toast_kind_ = kind;
    toast_until_ = std::chrono::steady_clock::now() + std::chrono::seconds(4);
    RenderToast();
}

void PhaserController::ApplyBodyThemeClass() {
    if (!doc_) return;
    if (auto* body = doc_->GetElementById("app-body")) {
        body->SetClass("theme-light", settings_.theme == Theme::Light);
    }
}

std::string PhaserController::LookupPhaseName(uint32_t id) const {
    for (const auto& pn : phase_names_) {
        if (pn.id == id) return pn.name;
    }
    if (id == DEFAULT_PHASE) return "Default Unphased";
    return "";
}

std::string PhaserController::ResolvePhaseNamesList(const std::string& space_ids) const {
    std::istringstream iss(space_ids);
    std::string tok;
    std::string out;
    while (iss >> tok) {
        uint32_t id = ParseU32(tok, 0);
        if (id == 0) continue;
        std::string nm = LookupPhaseName(id);
        if (!nm.empty()) {
            if (!out.empty()) out += ", ";
            out += std::to_string(id) + ": " + nm;
        }
    }
    return out;
}

uint32_t PhaserController::EffectiveActiveZoneId() const {
    if (active_zone_id_ > 0) return active_zone_id_;
    if (!phase_defs_.empty()) {
        uint32_t z = phase_defs_[0].zone_id;
        if (z > 0) {
            bool same = true;
            for (const auto& pd : phase_defs_) {
                if (pd.zone_id != z) { same = false; break; }
            }
            if (same) return z;
        }
    }
    return 0;
}

std::string PhaserController::GetActiveZoneSummaryText() const {
    uint32_t z = EffectiveActiveZoneId();
    if (z == 0) return "";
    std::string raw;
    for (const auto& dz : db_zones_) {
        if (dz.zone_id == z && !dz.sample_comment.empty()) {
            raw = dz.sample_comment;
            break;
        }
    }
    if (raw.empty()) {
        for (const auto& pd : phase_defs_) {
            if (pd.zone_id == z && !pd.comment.empty()) {
                raw = pd.comment;
                break;
            }
        }
    }
    if (raw.size() > 34) raw = raw.substr(0, 31) + "...";
    return raw;
}

std::string PhaserController::BuildSidebarZoneListRml() const {
    std::ostringstream html;
    if (db_zones_.empty()) {
        if (!connected_) {
            html << "<div style=\"font-size:11dp;color:#7d8590;padding:4dp;\">Connect to browse all DB zones.</div>";
        } else if (zones_loading_) {
            html << "<div style=\"font-size:11dp;color:#56d4dd;padding:4dp;\">Loading zones from DB...</div>";
        } else {
            html << "<button class=\"btn-ghost\" style=\"width:100%;\" data-action=\"refresh-zones\">Fetch DB Zones</button>";
        }
        return html.str();
    }

    std::string q = ToLower(sidebar_zone_filter_);
    uint32_t eff_z = EffectiveActiveZoneId();
    int shown = 0;
    for (const auto& z : db_zones_) {
        if (!q.empty()) {
            std::string hay = ToLower(std::to_string(z.zone_id) + " " + z.sample_phases + " " + z.sample_comment);
            if (hay.find(q) == std::string::npos) continue;
        }
        if (shown >= 45) break;
        ++shown;
        bool is_act = (eff_z > 0 && z.zone_id == eff_z);
        std::string cmt = z.sample_comment;
        if (cmt.size() > 20) cmt = cmt.substr(0, 17) + "...";
        html << "<button class=\"sidebar-zone-item" << (is_act ? " active" : "") << "\" data-action=\"pick-zone\" data-zone=\"" << z.zone_id << "\">"
             << "<span><b>" << z.zone_id << "</b>" << (cmt.empty() ? "" : (" " + EscapeXml(cmt))) << "</span>"
             << "<span class=\"badge badge-cyan\">" << z.phase_count << "</span>"
             << "</button>";
    }
    if (shown == 0) {
        html << "<div style=\"font-size:11dp;color:#7d8590;padding:4dp;\">No matching zones.</div>";
    }
    return html.str();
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
    auto* el = doc_->GetElementById("sidebar");
    if (!el) return;

    std::ostringstream html;
    html << "<div class=\"sidebar-header\">"
         << "<div class=\"brand-wrap\"><span class=\"logo-flux\">Flux</span><span class=\"logo-phaser\">Phaser</span></div>"
         << "<div class=\"header-buttons\">"
         << "<button class=\"icon-square-btn\" data-action=\"toggle-theme\" title=\"" << EscapeXml(T("theme")) << "\">"
         << (settings_.theme == Theme::Dark ? "D" : "L") << "</button>"
         << "<button class=\"icon-square-btn\" data-action=\"toggle-lang\" title=\"" << EscapeXml(T("language")) << "\">"
         << (settings_.lang == Lang::En ? "EN" : "HU") << "</button>"
         << "</div></div>";

    html << "<div class=\"sidebar-section\" style=\"margin-bottom:10dp;\">"
         << "<div class=\"section-title\">" << EscapeXml(T("database")) << "</div>"
         << "<button class=\"db-status-btn" << (connected_ ? " connected" : "") << "\" data-action=\"open-db\">"
         << "<span class=\"db-dot" << (connected_ ? " connected" : "") << "\"></span>"
         << "<span>" << EscapeXml(connected_ ? (T("connected") + " (" + settings_.db.database + ")") : T("disconnected")) << "</span>"
         << "</button>"
         << "<button class=\"btn-ghost\" style=\"width:100%;\" data-action=\"load-db\">" << EscapeXml(T("loadFromDb")) << "</button>"
         << "</div>";

    uint32_t eff_z = EffectiveActiveZoneId();
    std::string zsum = GetActiveZoneSummaryText();
    html << "<div class=\"active-zone-card\">"
         << "<div class=\"section-title\" style=\"margin-bottom:3dp;\">" << EscapeXml(T("activeZone")) << "</div>"
         << "<div class=\"active-zone-title\">"
         << (eff_z > 0 ? ("Zone " + std::to_string(eff_z)) : EscapeXml(T("noZoneSelected")))
         << "</div>"
         << "<div class=\"active-zone-sub\">"
         << (!zsum.empty() ? EscapeXml(zsum) : (std::to_string(phase_defs_.size()) + " phases | " + std::to_string(zone_spawns_.size()) + " spawns"))
         << "</div>"
         << "<div class=\"active-zone-actions\">"
         << "<button class=\"btn-cyan\" data-action=\"open-zone-browser\">" << EscapeXml(T("switchZone")) << "</button>"
         << "<button class=\"btn-primary\" data-action=\"add-phase-to-zone\">+ Phase</button>"
         << "<button class=\"btn-ghost\" data-action=\"nav\" data-mod=\"" << static_cast<int>(Module::Spawns) << "\">Spawns</button>"
         << "</div></div>";

    html << "<div class=\"field-label\">" << EscapeXml(T("sidebarZoneFilter")) << "</div>"
         << "<input type=\"text\" class=\"text\" style=\"width:100%;margin-bottom:5dp;\" data-input=\"sb-zone-filter\" value=\""
         << EscapeXml(sidebar_zone_filter_) << "\" />"
         << "<div id=\"sb-zone-list\" class=\"sidebar-zone-list\">"
         << BuildSidebarZoneListRml()
         << "</div>";

    auto nav_btn = [&](Module m, const std::string& label, size_t cnt, const char* badge_cls = "badge-cyan") {
        bool act = (active_module_ == m);
        html << "<button class=\"nav-btn" << (act ? " active" : "") << "\" data-action=\"nav\" data-mod=\"" << static_cast<int>(m) << "\">"
             << "<span>" << EscapeXml(label) << "</span>";
        if (cnt > 0) {
            html << "<span class=\"badge " << badge_cls << "\">" << cnt << "</span>";
        }
        html << "</button>";
    };

    html << "<div class=\"section-title\">Phasing Modules</div>"
         << "<div class=\"nav-list\">";
    nav_btn(Module::PhaseDefs, T("navPhaseDefs"), phase_defs_.size(), "badge-cyan");
    nav_btn(Module::PhaseArea, T("navPhaseArea"), phase_areas_.size(), "badge-green");
    nav_btn(Module::Terrain, T("navTerrain"), terrain_swaps_.size() + terrain_worldmaps_.size(), "badge-orange");
    nav_btn(Module::PhaseNames, T("navPhaseNames"), phase_names_.size(), "badge-blue");
    nav_btn(Module::Spawns, T("navSpawns"), zone_spawns_.size() + spawn_batches_.size() + spell_phases_.size(), "badge-purple");
    nav_btn(Module::Templates, T("navTemplates"), GetPhasePresets().size(), "badge-cyan");
    nav_btn(Module::SqlStudio, T("navSqlStudio"), 0);
    html << "</div><div class=\"section-title\">" << (settings_.lang == Lang::Hu ? "Munkamenet" : "Workspace") << "</div>"
         << "<button class=\"btn-ghost\" data-action=\"undo-workspace\">Undo</button> "
         << "<button class=\"btn-ghost\" data-action=\"redo-workspace\">Redo</button> "
         << "<button class=\"btn-ghost\" data-action=\"save-project\">" << (settings_.lang == Lang::Hu ? "Mentés" : "Save") << "</button> "
         << "<button class=\"btn-ghost\" data-action=\"open-project\">" << (settings_.lang == Lang::Hu ? "Megnyitás" : "Open") << "</button>";

    html << "<div class=\"sidebar-footer\">"
         << "<span class=\"badge badge-cyan\">HeronCore BFA Phasing</span>"
         << "</div>";

    el->SetInnerRML(html.str());
}

PhaseWorkspaceData PhaserController::BuildWorkspaceData() const {
    PhaseWorkspaceData ws;
    ws.phase_defs = phase_defs_;
    ws.phase_areas = phase_areas_;
    ws.clear_phase_area_ids.assign(clear_phase_area_ids_.begin(), clear_phase_area_ids_.end());
    ws.phase_names = phase_names_;
    ws.terrain_swaps = terrain_swaps_;
    ws.terrain_worldmaps = terrain_worldmaps_;
    ws.spell_phases = spell_phases_;
    ws.conditions = conditions_;
    ws.spawn_batches = spawn_batches_;
    ws.zone_spawns = zone_spawns_;
    ws.include_create_phase_name = settings_.create_phase_name_table;
    ws.include_phase_name_sql = export_include_phase_name_;
    ws.clear_phase_area_for_zones = export_clear_phase_area_;
    ws.update_title = export_title_;
    return ws;
}

void PhaserController::RenderTopbar() {
    if (!doc_) return;
    auto* el = doc_->GetElementById("topbar");
    if (!el) return;

    auto ws = BuildWorkspaceData();
    std::string sql = GenerateFullPhasingSQL(ws, false);
    auto stmts = SplitSqlStatements(sql);
    bool fs = is_fullscreen_ ? is_fullscreen_() : false;
    uint32_t eff_z = EffectiveActiveZoneId();
    std::string zsum = GetActiveZoneSummaryText();

    std::ostringstream html;
    html << "<div class=\"topbar-left\">"
         << "<button class=\"zone-topbar-pill" << (eff_z == 0 ? " empty" : "") << "\" data-action=\"open-zone-browser\">"
         << (eff_z > 0
             ? (EscapeXml(T("activeZone")) + ": Zone " + std::to_string(eff_z) + (zsum.empty() ? "" : (" - " + EscapeXml(zsum))))
             : (EscapeXml(T("noZoneSelected")) + " - " + EscapeXml(T("browseZones"))))
         << "</button>"
         << "<span class=\"badge badge-cyan\">PhaseDefs: " << phase_defs_.size() << "</span>"
         << "<span class=\"badge badge-purple\">Conds: " << conditions_.size() << "</span>"
         << "<span class=\"badge badge-blue\">Spawns: " << zone_spawns_.size() << "</span>"
         << "<span class=\"badge badge-green\">" << stmts.size() << " SQL stmts</span>"
         << "</div>"
         << "<div class=\"topbar-right\">"
         << "<button class=\"btn-ghost\" data-action=\"clear-all\">Clear</button>"
         << "<button class=\"btn-blue\" data-action=\"copy-sql\">" << EscapeXml(T("copy")) << "</button>"
         << "<button class=\"btn-ghost\" data-action=\"export-sql\">" << EscapeXml(T("exportSql")) << "</button>"
         << "<button class=\"btn-primary\" data-action=\"open-export-update\">" << EscapeXml(T("exportUpdate")) << "</button>"
         << "<button class=\"btn-exec" << ((!connected_ || stmts.empty()) ? " disabled" : "") << "\" data-action=\"ask-run-sql\">"
         << EscapeXml(T("runSql")) << "</button>"
         << "<button class=\"btn-ghost\" data-action=\"toggle-fullscreen\" title=\"" << EscapeXml(T("fullscreen")) << "\">" << (fs ? "Win" : "F11") << "</button>"
         << "</div>";

    el->SetInnerRML(html.str());
}

void PhaserController::RenderContent() {
    if (!doc_) return;
    switch (active_module_) {
        case Module::PhaseDefs: RenderPhaseDefs(); break;
        case Module::PhaseArea: RenderPhaseArea(); break;
        case Module::Terrain: RenderTerrain(); break;
        case Module::PhaseNames: RenderPhaseNames(); break;
        case Module::Spawns: RenderSpawns(); break;
        case Module::Templates: RenderTemplates(); break;
        case Module::SqlStudio: RenderSqlStudio(); break;
    }
}

void PhaserController::RenderPhaseDefs() {
    auto* el = doc_->GetElementById("content-body");
    if (!el) return;

    auto pd_key = [](const PhaseDefinitionRow& pd) -> uint64_t {
        return (static_cast<uint64_t>(pd.zone_id) << 16) | static_cast<uint64_t>(pd.entry);
    };

    std::ostringstream html;
    html << "<div class=\"glass-card module-header\">"
         << "<div class=\"module-title-col\"><div class=\"module-title\">" << EscapeXml(T("phaseDefsTitle")) << "</div>"
         << "<div class=\"module-sub\">" << EscapeXml(T("phaseDefsSub")) << "</div></div>"
         << "<div style=\"display:flex;flex-direction:row;\">"
         << "<button class=\"btn-ghost\" style=\"margin-right:6dp;\" data-action=\"expand-all-pd\">Expand All</button>"
         << "<button class=\"btn-ghost\" style=\"margin-right:6dp;\" data-action=\"collapse-all-pd\">Collapse All</button>"
         << "<button class=\"btn-primary\" data-action=\"add-phasedef\">" << EscapeXml(T("addRow")) << "</button>"
         << "</div></div>";

    // Zone Management Toolbar (Load existing zone / Browse DB zones / Add Phase to Zone / Filter)
    html << "<div class=\"glass-card\" style=\"padding:11dp 15dp;margin-bottom:12dp;display:flex;flex-direction:row;flex-wrap:wrap;align-items:flex-end;justify-content:space-between;\">"
         << "<div style=\"display:flex;flex-direction:row;flex-wrap:wrap;align-items:flex-end;\">"
         << "<div class=\"field-cell\" style=\"margin-bottom:0;\"><div class=\"field-label\">Zone ID</div>"
         << "<input type=\"text\" class=\"text\" style=\"width:100dp;\" data-input=\"zone-id-inp\" value=\"" << EscapeXml(zone_input_str_) << "\" /></div>"
         << "<button class=\"btn-blue\" style=\"margin-right:6dp;\" data-action=\"load-zone-btn\">" << EscapeXml(T("loadZone")) << "</button>"
         << "<button class=\"btn-cyan\" style=\"margin-right:6dp;\" data-action=\"open-zone-browser\">"
         << EscapeXml(T("browseZones")) << (db_zones_.empty() ? "" : (" (" + std::to_string(db_zones_.size()) + ")")) << "</button>"
         << "<button class=\"btn-primary\" data-action=\"add-phase-to-zone\">" << EscapeXml(T("addPhaseToZone")) << "</button>"
         << "</div>"
         << "<div class=\"field-cell\" style=\"margin-right:0;margin-bottom:0;\"><div class=\"field-label\">" << EscapeXml(T("filterPhases")) << "</div>"
         << "<input type=\"text\" class=\"text\" style=\"width:220dp;\" data-input=\"pd-list-filter\" value=\"" << EscapeXml(phase_list_filter_) << "\" /></div>"
         << "</div>";

    if (phase_defs_.empty()) {
        html << "<div class=\"glass-card\" style=\"padding:24dp;text-align:center;color:#8b949e;\">"
             << "No phase_definitions in workspace. Enter a <b>Zone ID</b> and click <b>Load Zone</b>, click <b>Browse Zones</b>, or click <b>+ Add Phase to Zone</b>.</div>";
    }

    std::string pfilt = ToLower(phase_list_filter_);
    for (size_t i = 0; i < phase_defs_.size(); ++i) {
        const auto& pd = phase_defs_[i];
        if (!pfilt.empty()) {
            std::string hay = ToLower(std::to_string(pd.zone_id) + " " + std::to_string(pd.entry) + " " + pd.phase_id + " " + pd.comment);
            if (hay.find(pfilt) == std::string::npos) continue;
        }
        std::string resolved = ResolvePhaseNamesList(pd.phase_id);
        bool is_exp = expanded_phase_defs_.count(pd_key(pd)) > 0;

        int cond_cnt = 0;
        for (const auto& c : conditions_) {
            if (c.source_type == 23 && c.source_group == pd.zone_id && c.source_entry == static_cast<int32_t>(pd.entry)) {
                ++cond_cnt;
            }
        }

        html << "<div class=\"glass-phase phase-card\">"
             << "<div class=\"phase-card-head" << (is_exp ? " expanded" : "") << "\" data-action=\"toggle-pd-exp\" data-idx=\"" << i << "\">"
             << "<div class=\"phase-card-left\">"
             << "<span style=\"font-weight:bold;color:#8b949e;width:14dp;\">" << (is_exp ? "v" : "&gt;") << "</span>"
             << "<span class=\"badge badge-cyan\">Zone " << pd.zone_id << "</span>"
             << "<span class=\"badge badge-purple\">Entry #" << pd.entry << "</span>"
             << "<span class=\"badge badge-green\">PhaseId: " << EscapeXml(pd.phase_id.empty() ? "(none)" : pd.phase_id) << "</span>";
        if (cond_cnt > 0) {
            html << "<span class=\"badge badge-blue\">" << cond_cnt << " cond</span>";
        }
        if (pd.flags > 0) {
            html << "<span class=\"badge badge-orange\">" << EscapeXml(FormatPhasingFlags(pd.flags)) << "</span>";
        }
        if (!pd.comment.empty()) {
            html << "<span style=\"font-size:12dp;color:#c9d1d9;\">" << EscapeXml(pd.comment) << "</span>";
        }
        if (!resolved.empty()) {
            html << "<span style=\"font-size:11.5dp;color:#56d4dd;\">" << EscapeXml(resolved) << "</span>";
        }
        html << "</div>"
             << "<div style=\"display:flex;flex-direction:row;\">";
        if (!pd.phase_id.empty()) {
            html << "<button class=\"btn-cyan\" style=\"margin-right:6dp;\" data-action=\"jump-phase-spawns\" data-phase=\"" << EscapeXml(pd.phase_id) << "\">Spawns</button>";
        }
        html << "<button class=\"btn-ghost\" style=\"margin-right:6dp;\" data-action=\"open-pd-flags\" data-idx=\"" << i << "\">Flags (" << static_cast<int>(pd.flags) << ")</button>"
             << "<button class=\"btn-blue\" style=\"margin-right:6dp;\" data-action=\"dup-phasedef\" data-idx=\"" << i << "\">" << EscapeXml(T("duplicate")) << "</button>"
             << "<button class=\"btn-danger\" data-action=\"del-phasedef\" data-idx=\"" << i << "\">" << EscapeXml(T("delete")) << "</button>"
             << "</div></div>";

        if (!is_exp) {
            html << "</div>";
            continue;
        }

        html << "<div class=\"grid-row\">"
             << "<div class=\"field-cell\"><div class=\"field-label\">zoneId</div><input type=\"text\" class=\"text\" style=\"width:95dp;\" data-input=\"pd-zone\" data-idx=\"" << i << "\" value=\"" << pd.zone_id << "\" /></div>"
             << "<div class=\"field-cell\"><div class=\"field-label\">entry</div><input type=\"text\" class=\"text\" style=\"width:72dp;\" data-input=\"pd-entry\" data-idx=\"" << i << "\" value=\"" << pd.entry << "\" /></div>"
             << "<div class=\"field-cell\"><div class=\"field-label\">phaseId (space-separated)</div><input type=\"text\" class=\"text\" style=\"width:170dp;\" data-input=\"pd-phaseid\" data-idx=\"" << i << "\" value=\"" << EscapeXml(pd.phase_id) << "\" /></div>"
             << "<div class=\"field-cell\"><div class=\"field-label\">PreloadMapID</div><input type=\"text\" class=\"text\" style=\"width:95dp;\" data-input=\"pd-preload\" data-idx=\"" << i << "\" value=\"" << pd.preload_map_id << "\" /></div>"
             << "<div class=\"field-cell\"><div class=\"field-label\">UiWorldMapAreaID</div><input type=\"text\" class=\"text\" style=\"width:110dp;\" data-input=\"pd-wma\" data-idx=\"" << i << "\" value=\"" << pd.ui_worldmap_area_id << "\" /></div>"
             << "<div class=\"field-cell\" style=\"flex:1;min-width:180dp;margin-right:0;\"><div class=\"field-label\">comment</div><input type=\"text\" class=\"text\" style=\"width:100%;\" data-input=\"pd-comment\" data-idx=\"" << i << "\" value=\"" << EscapeXml(pd.comment) << "\" /></div>"
             << "</div>";

        // Matching conditions grouped by ElseGroup (AND within ElseGroup, OR between ElseGroups)
        std::map<uint32_t, std::vector<size_t>> groups;
        for (size_t ci = 0; ci < conditions_.size(); ++ci) {
            const auto& c = conditions_[ci];
            if (c.source_type != 23 || c.source_group != pd.zone_id || c.source_entry != static_cast<int32_t>(pd.entry)) continue;
            groups[c.else_group].push_back(ci);
        }

        auto flbl = [&](const ConditionFieldMeta& fm, const char* fb) {
            const std::string& s = (settings_.lang == Lang::Hu) ? fm.label_hu : fm.label_en;
            return s.empty() ? std::string(fb) : s;
        };

        if (!groups.empty()) {
            std::ostringstream expr;
            bool first_g = true;
            for (const auto& [eg, gidxs] : groups) {
                (void)eg;
                if (!first_g) expr << " OR ";
                first_g = false;
                bool paren = (groups.size() > 1 && gidxs.size() > 1);
                if (paren) expr << "(";
                for (size_t gi = 0; gi < gidxs.size(); ++gi) {
                    if (gi > 0) expr << " AND ";
                    expr << DescribeCondition(conditions_[gidxs[gi]]);
                }
                if (paren) expr << ")";
            }
            html << "<div class=\"logic-summary-bar\">"
                 << "<span class=\"badge badge-cyan\" style=\"margin-right:8dp;\">LOGIC</span>"
                 << "<span>" << EscapeXml(expr.str()) << "</span>"
                 << "</div>";

            bool first_box = true;
            for (const auto& [eg, gidxs] : groups) {
                if (!first_box) {
                    html << "<div class=\"or-divider\">"
                         << "<div class=\"or-line\"></div>"
                         << "<span class=\"or-pill\">OR</span>"
                         << "<div class=\"or-line\"></div>"
                         << "</div>";
                }
                first_box = false;

                html << "<div class=\"else-group-box\">"
                     << "<div class=\"else-group-head\">"
                     << "<div class=\"else-group-left\">"
                     << "<span class=\"badge badge-orange\">ElseGroup #" << eg << "</span>"
                     << "<span class=\"else-group-hint\">" << EscapeXml(T("andGroupHint")) << "</span>"
                     << "</div>"
                     << "<button class=\"btn-cyan\" data-action=\"add-pd-cond-group\" data-idx=\"" << i << "\" data-elsegroup=\"" << eg << "\">" << EscapeXml(T("addAndCond")) << "</button>"
                     << "</div>";

                for (size_t ci : gidxs) {
                    const auto& c = conditions_[ci];
                    auto meta = GetConditionMeta(c.condition_type);
                    bool wl_ok = IsAllowedForPhaseDefinition(c.condition_type);
                    html << "<div class=\"glass-cond cond-box\">"
                         << "<div class=\"cond-top\">"
                         << "<div class=\"cond-top-left\">"
                         << "<span class=\"badge badge-orange\">ElseGroup: " << c.else_group << "</span>"
                         << "<button class=\"searchable-trigger\" style=\"min-width:240dp;\" data-action=\"open-cond-select\" data-idx=\"" << ci << "\" data-val=\"" << c.condition_type << "\">"
                         << "<span>" << c.condition_type << ": " << EscapeXml(GetConditionLabel(c.condition_type)) << "</span><span>v</span></button>"
                         << "<button class=\"btn-" << (c.negative ? "danger" : "ghost") << "\" data-action=\"toggle-cond-neg\" data-idx=\"" << ci << "\">" << (c.negative ? "NOT: ON" : "NOT: OFF") << "</button>"
                         << "<span class=\"badge " << (wl_ok ? "badge-green" : "badge-red") << "\">" << EscapeXml(wl_ok ? T("whitelistOk") : T("whitelistWarn")) << "</span>"
                         << "</div>"
                         << "<button class=\"btn-danger\" data-action=\"del-cond\" data-idx=\"" << ci << "\">X</button>"
                         << "</div>"
                         << "<div class=\"grid-row\">"
                         << "<div class=\"field-cell\"><div class=\"field-label\">ElseGroup</div><input type=\"text\" class=\"text\" style=\"width:75dp;\" data-input=\"c-else\" data-idx=\"" << ci << "\" value=\"" << c.else_group << "\" /></div>";
                    if (meta.has_value1) {
                        html << "<div class=\"field-cell\"><div class=\"field-label\">" << EscapeXml(flbl(meta.value1, "Value1")) << "</div>"
                             << "<input type=\"text\" class=\"text\" style=\"width:110dp;\" data-input=\"c-v1\" data-idx=\"" << ci << "\" value=\"" << c.value1 << "\" /></div>";
                    }
                    if (meta.has_value2) {
                        html << "<div class=\"field-cell\"><div class=\"field-label\">" << EscapeXml(flbl(meta.value2, "Value2")) << "</div>"
                             << "<input type=\"text\" class=\"text\" style=\"width:110dp;\" data-input=\"c-v2\" data-idx=\"" << ci << "\" value=\"" << c.value2 << "\" /></div>";
                    }
                    if (meta.has_value3) {
                        html << "<div class=\"field-cell\"><div class=\"field-label\">" << EscapeXml(flbl(meta.value3, "Value3")) << "</div>"
                             << "<input type=\"text\" class=\"text\" style=\"width:110dp;\" data-input=\"c-v3\" data-idx=\"" << ci << "\" value=\"" << c.value3 << "\" /></div>";
                    }
                    html << "<div class=\"field-cell\" style=\"flex:1;min-width:150dp;margin-right:0;\"><div class=\"field-label\">Comment</div>"
                         << "<input type=\"text\" class=\"text\" style=\"width:100%;\" data-input=\"c-comment\" data-idx=\"" << ci << "\" value=\"" << EscapeXml(c.comment) << "\" /></div>"
                         << "</div></div>";
                }
                html << "</div>";
            }
        }

        html << "<div style=\"display:flex;flex-direction:row;flex-wrap:wrap;margin-top:8dp;\">"
             << "<button class=\"btn-cyan\" style=\"margin-right:6dp;margin-bottom:4dp;\" data-action=\"add-pd-cond\" data-idx=\"" << i << "\">" << EscapeXml(T("addCondition")) << "</button>"
             << "<button class=\"btn-blue\" style=\"margin-right:6dp;margin-bottom:4dp;\" data-action=\"add-pd-or-group\" data-idx=\"" << i << "\">" << EscapeXml(T("addOrGroup")) << "</button>"
             << "<button class=\"btn-ghost\" style=\"margin-right:6dp;margin-bottom:4dp;\" data-action=\"quick-gate\" data-idx=\"" << i << "\" data-gate=\"before_quest\">+ Before Quest</button>"
             << "<button class=\"btn-ghost\" style=\"margin-right:6dp;margin-bottom:4dp;\" data-action=\"quick-gate\" data-idx=\"" << i << "\" data-gate=\"active_quest\">+ Active Quest</button>"
             << "<button class=\"btn-ghost\" style=\"margin-right:6dp;margin-bottom:4dp;\" data-action=\"quick-gate\" data-idx=\"" << i << "\" data-gate=\"after_quest\">+ After Quest</button>"
             << "<button class=\"btn-blue\" style=\"margin-right:6dp;margin-bottom:4dp;\" data-action=\"quick-gate\" data-idx=\"" << i << "\" data-gate=\"quest_window\">+ Quest Window (Q1..Q2)</button>"
             << "<button class=\"btn-ghost\" style=\"margin-bottom:4dp;\" data-action=\"quick-gate\" data-idx=\"" << i << "\" data-gate=\"aura\">+ Aura Gate</button>"
             << "</div>"
             << "</div>";
    }

    el->SetInnerRML(html.str());
}

void PhaserController::RenderPhaseArea() {
    auto* el = doc_->GetElementById("content-body");
    if (!el) return;

    std::ostringstream html;
    html << "<div class=\"glass-card module-header\">"
         << "<div class=\"module-title-col\"><div class=\"module-title\">" << EscapeXml(T("phaseAreaTitle")) << "</div>"
         << "<div class=\"module-sub\">" << EscapeXml(T("phaseAreaSub")) << "</div></div>"
         << "<button class=\"btn-primary\" data-action=\"add-phasearea\">" << EscapeXml(T("addRow")) << "</button>"
         << "</div>";

    for (size_t i = 0; i < phase_areas_.size(); ++i) {
        const auto& pa = phase_areas_[i];
        std::string pname = LookupPhaseName(pa.phase_id);
        html << "<div class=\"glass-phase phase-card\">"
             << "<div class=\"phase-card-head\">"
             << "<div class=\"phase-card-left\">"
             << "<span class=\"badge badge-green\">AreaId: " << pa.area_id << "</span>"
             << "<span class=\"badge badge-cyan\">PhaseId: " << pa.phase_id << "</span>";
        if (!pname.empty()) html << "<span style=\"color:#56d4dd;font-size:12dp;\">" << EscapeXml(pname) << "</span>";
        if (pa.disabled) html << "<span class=\"badge badge-red\">DISABLED (disables=11)</span>";
        html << "</div>"
             << "<div style=\"display:flex;flex-direction:row;\">"
             << "<button class=\"btn-blue\" style=\"margin-right:6dp;\" data-action=\"convert-area\" data-idx=\"" << i << "\">" << EscapeXml(T("convertToCond")) << "</button>"
             << "<button class=\"btn-" << (pa.disabled ? "orange" : "ghost") << "\" style=\"margin-right:6dp;\" data-action=\"toggle-pa-disabled\" data-idx=\"" << i << "\">" << (pa.disabled ? "Enable" : "Disable") << "</button>"
             << "<button class=\"btn-danger\" data-action=\"del-phasearea\" data-idx=\"" << i << "\">" << EscapeXml(T("delete")) << "</button>"
             << "</div></div>"
             << "<div class=\"grid-row\">"
             << "<div class=\"field-cell\"><div class=\"field-label\">AreaId</div><input type=\"text\" class=\"text\" style=\"width:110dp;\" data-input=\"pa-area\" data-idx=\"" << i << "\" value=\"" << pa.area_id << "\" /></div>"
             << "<div class=\"field-cell\"><div class=\"field-label\">PhaseId</div><input type=\"text\" class=\"text\" style=\"width:110dp;\" data-input=\"pa-phase\" data-idx=\"" << i << "\" value=\"" << pa.phase_id << "\" /></div>"
             << "<div class=\"field-cell\" style=\"flex:1;min-width:220dp;margin-right:0;\"><div class=\"field-label\">Comment</div><input type=\"text\" class=\"text\" style=\"width:100%;\" data-input=\"pa-comment\" data-idx=\"" << i << "\" value=\"" << EscapeXml(pa.comment) << "\" /></div>"
             << "</div></div>";
    }
    el->SetInnerRML(html.str());
}

void PhaserController::RenderTerrain() {
    auto* el = doc_->GetElementById("content-body");
    if (!el) return;

    std::ostringstream html;
    html << "<div class=\"glass-card module-header\">"
         << "<div class=\"module-title-col\"><div class=\"module-title\">" << EscapeXml(T("terrainTitle")) << "</div>"
         << "<div class=\"module-sub\">" << EscapeXml(T("terrainSub")) << "</div></div>"
         << "<div style=\"display:flex;flex-direction:row;\">"
         << "<button class=\"btn-primary\" style=\"margin-right:6dp;\" data-action=\"add-tswap\">+ TerrainSwap</button>"
         << "<button class=\"btn-cyan\" style=\"margin-right:6dp;\" data-action=\"add-tworld\">+ WorldMap</button>"
         << "<button class=\"btn-blue\" data-action=\"add-ts-cond\">+ Swap Cond (35)</button>"
         << "</div></div>";

    for (size_t i = 0; i < terrain_swaps_.size(); ++i) {
        const auto& ts = terrain_swaps_[i];
        html << "<div class=\"glass-phase phase-card\">"
             << "<div class=\"phase-card-head\">"
             << "<div class=\"phase-card-left\"><span class=\"badge badge-orange\">terrain_swap_defaults</span><span class=\"badge badge-cyan\">Map " << ts.map_id << " -> Swap " << ts.terrain_swap_map << "</span></div>"
             << "<button class=\"btn-danger\" data-action=\"del-tswap\" data-idx=\"" << i << "\">" << EscapeXml(T("delete")) << "</button></div>"
             << "<div class=\"grid-row\">"
             << "<div class=\"field-cell\"><div class=\"field-label\">MapId</div><input type=\"text\" class=\"text\" style=\"width:110dp;\" data-input=\"ts-map\" data-idx=\"" << i << "\" value=\"" << ts.map_id << "\" /></div>"
             << "<div class=\"field-cell\"><div class=\"field-label\">TerrainSwapMap</div><input type=\"text\" class=\"text\" style=\"width:130dp;\" data-input=\"ts-swap\" data-idx=\"" << i << "\" value=\"" << ts.terrain_swap_map << "\" /></div>"
             << "<div class=\"field-cell\" style=\"flex:1;margin-right:0;\"><div class=\"field-label\">Comment</div><input type=\"text\" class=\"text\" style=\"width:100%;\" data-input=\"ts-comment\" data-idx=\"" << i << "\" value=\"" << EscapeXml(ts.comment) << "\" /></div>"
             << "</div></div>";
    }

    for (size_t i = 0; i < terrain_worldmaps_.size(); ++i) {
        const auto& tw = terrain_worldmaps_[i];
        html << "<div class=\"glass-phase phase-card\">"
             << "<div class=\"phase-card-head\">"
             << "<div class=\"phase-card-left\"><span class=\"badge badge-blue\">terrain_worldmap</span><span class=\"badge badge-cyan\">Swap " << tw.terrain_swap_map << " -> UIArea " << tw.world_map_area << "</span></div>"
             << "<button class=\"btn-danger\" data-action=\"del-tworld\" data-idx=\"" << i << "\">" << EscapeXml(T("delete")) << "</button></div>"
             << "<div class=\"grid-row\">"
             << "<div class=\"field-cell\"><div class=\"field-label\">TerrainSwapMap</div><input type=\"text\" class=\"text\" style=\"width:130dp;\" data-input=\"tw-swap\" data-idx=\"" << i << "\" value=\"" << tw.terrain_swap_map << "\" /></div>"
             << "<div class=\"field-cell\"><div class=\"field-label\">WorldMapArea</div><input type=\"text\" class=\"text\" style=\"width:130dp;\" data-input=\"tw-area\" data-idx=\"" << i << "\" value=\"" << tw.world_map_area << "\" /></div>"
             << "<div class=\"field-cell\" style=\"flex:1;margin-right:0;\"><div class=\"field-label\">Comment</div><input type=\"text\" class=\"text\" style=\"width:100%;\" data-input=\"tw-comment\" data-idx=\"" << i << "\" value=\"" << EscapeXml(tw.comment) << "\" /></div>"
             << "</div></div>";
    }

    for (size_t ci = 0; ci < conditions_.size(); ++ci) {
        const auto& c = conditions_[ci];
        if (c.source_type != 35) continue;
        html << "<div class=\"glass-cond cond-box\" style=\"margin-bottom:10dp;\">"
             << "<div class=\"cond-top\"><div class=\"cond-top-left\">"
             << "<span class=\"badge badge-orange\">SourceType=35 (TERRAIN_SWAP)</span>"
             << "<button class=\"searchable-trigger\" style=\"min-width:220dp;\" data-action=\"open-cond-select\" data-idx=\"" << ci << "\" data-val=\"" << c.condition_type << "\">"
             << "<span>" << c.condition_type << ": " << EscapeXml(GetConditionLabel(c.condition_type)) << "</span><span>v</span></button>"
             << "<button class=\"btn-" << (c.negative ? "danger" : "ghost") << "\" data-action=\"toggle-cond-neg\" data-idx=\"" << ci << "\">" << (c.negative ? "NOT: ON" : "NOT: OFF") << "</button>"
             << "</div><button class=\"btn-danger\" data-action=\"del-cond\" data-idx=\"" << ci << "\">X</button></div>"
             << "<div class=\"grid-row\">"
             << "<div class=\"field-cell\"><div class=\"field-label\">TerrainSwapMap (SourceEntry)</div><input type=\"text\" class=\"text\" style=\"width:140dp;\" data-input=\"c-entry\" data-idx=\"" << ci << "\" value=\"" << c.source_entry << "\" /></div>"
             << "<div class=\"field-cell\"><div class=\"field-label\">Value1</div><input type=\"text\" class=\"text\" style=\"width:100dp;\" data-input=\"c-v1\" data-idx=\"" << ci << "\" value=\"" << c.value1 << "\" /></div>"
             << "<div class=\"field-cell\"><div class=\"field-label\">Value2</div><input type=\"text\" class=\"text\" style=\"width:100dp;\" data-input=\"c-v2\" data-idx=\"" << ci << "\" value=\"" << c.value2 << "\" /></div>"
             << "<div class=\"field-cell\" style=\"flex:1;margin-right:0;\"><div class=\"field-label\">Comment</div><input type=\"text\" class=\"text\" style=\"width:100%;\" data-input=\"c-comment\" data-idx=\"" << ci << "\" value=\"" << EscapeXml(c.comment) << "\" /></div>"
             << "</div></div>";
    }
    el->SetInnerRML(html.str());
}

void PhaserController::RenderPhaseNames() {
    auto* el = doc_->GetElementById("content-body");
    if (!el) return;

    std::ostringstream html;
    html << "<div class=\"glass-card module-header\">"
         << "<div class=\"module-title-col\"><div class=\"module-title\">" << EscapeXml(T("phaseNamesTitle")) << "</div>"
         << "<div class=\"module-sub\">" << EscapeXml(T("phaseNamesSub")) << "</div></div>"
         << "<div style=\"display:flex;flex-direction:row;\">"
         << "<button class=\"btn-" << (settings_.create_phase_name_table ? "cyan" : "ghost") << "\" style=\"margin-right:6dp;\" data-action=\"toggle-create-pn\">CREATE TABLE IF NOT EXISTS: "
         << (settings_.create_phase_name_table ? "ON" : "OFF") << "</button>"
         << "<button class=\"btn-primary\" data-action=\"add-pname\">" << EscapeXml(T("addRow")) << "</button>"
         << "</div></div>";

    for (size_t i = 0; i < phase_names_.size(); ++i) {
        const auto& pn = phase_names_[i];
        html << "<div class=\"glass-card phase-card\">"
             << "<div class=\"grid-row\" style=\"align-items:center;\">"
             << "<div class=\"field-cell\"><div class=\"field-label\">Phase ID</div><input type=\"text\" class=\"text\" style=\"width:110dp;\" data-input=\"pn-id\" data-idx=\"" << i << "\" value=\"" << pn.id << "\" /></div>"
             << "<div class=\"field-cell\" style=\"flex:1;\"><div class=\"field-label\">Phase Name / Description</div><input type=\"text\" class=\"text\" style=\"width:100%;\" data-input=\"pn-name\" data-idx=\"" << i << "\" value=\"" << EscapeXml(pn.name) << "\" /></div>"
             << "<button class=\"btn-danger\" data-action=\"del-pname\" data-idx=\"" << i << "\">" << EscapeXml(T("delete")) << "</button>"
             << "</div></div>";
    }
    el->SetInnerRML(html.str());
}

std::string PhaserController::BuildSpawnsListRml() const {
    std::ostringstream html;
    if (spawns_loading_) {
        html << "<div class=\"glass-card\" style=\"padding:18dp;text-align:center;color:#56d4dd;\">Loading spawns...</div>";
        return html.str();
    }
    if (creature_search_active_ && creature_search_guids_.empty()) {
        return "<div class=\"glass-card\" style=\"padding:16dp;\">No creature spawns found in the database.</div>";
    }
    if (zone_spawns_.empty()) {
        html << "<div class=\"glass-card\" style=\"padding:20dp;text-align:center;color:#8b949e;\">"
             << "No zone NPC / GameObject spawns loaded yet. Click <b>Load Zone Spawns</b> (for Active Zone) or <b>+ Add NPC</b> / <b>+ Add Object</b>."
             << "</div>";
        return html.str();
    }

    std::string q = ToLower(spawn_search_filter_);
    std::map<std::string, std::vector<size_t>> by_phase;
    size_t matched_total = 0;
    for (size_t i = 0; i < zone_spawns_.size(); ++i) {
        const auto& s = zone_spawns_[i];
        if (creature_search_active_ && (s.is_gameobject || s.is_new || !creature_search_guids_.count(s.guid))) continue;
        if (spawn_type_filter_ == "npc" && s.is_gameobject) continue;
        if (spawn_type_filter_ == "go" && !s.is_gameobject) continue;
        if (spawn_type_filter_ == "modified" && !(s.is_new || s.dirty || s.marked_delete)) continue;
        std::string spid = s.phase_id.empty() ? "169" : s.phase_id;
        if (!spawn_phase_filter_.empty()) {
            std::string padded = " " + spid + " ";
            if (spid != spawn_phase_filter_ && padded.find(" " + spawn_phase_filter_ + " ") == std::string::npos) continue;
        }
        if (!q.empty()) {
            std::string hay = ToLower(s.name + " " + std::to_string(s.entry) + " " + std::to_string(s.guid) + " " + spid);
            if (hay.find(q) == std::string::npos) continue;
        }
        by_phase[spid].push_back(i);
        ++matched_total;
    }

    if (matched_total == 0) {
        html << "<div class=\"glass-card\" style=\"padding:16dp;text-align:center;color:#8b949e;\">No spawns match the current filter.</div>";
        return html.str();
    }

    auto fmt1 = [](float v) -> std::string {
        std::ostringstream cs;
        cs << std::fixed << std::setprecision(1) << v;
        return cs.str();
    };
    auto fmt4 = [](float v) -> std::string {
        std::ostringstream cs;
        cs << std::fixed << std::setprecision(4) << v;
        return cs.str();
    };

    const size_t kMaxShown = 150;
    size_t shown = 0;
    for (const auto& [pid, idxs] : by_phase) {
        if (shown >= kMaxShown) break;
        int npc_c = 0, go_c = 0;
        for (size_t idx : idxs) {
            if (zone_spawns_[idx].is_gameobject) ++go_c;
            else ++npc_c;
        }
        std::string pname = ResolvePhaseNamesList(pid);
        html << "<div class=\"spawn-phase-group\">"
             << "<div class=\"spawn-phase-head\">"
             << "<div class=\"phase-card-left\">"
             << "<span class=\"badge badge-purple\">PhaseId: " << EscapeXml(pid) << "</span>";
        if (!pname.empty()) {
            html << "<span style=\"font-size:12dp;color:#56d4dd;\">" << EscapeXml(pname) << "</span>";
        }
        html << "<span class=\"badge badge-cyan\">" << npc_c << " NPC</span>"
             << "<span class=\"badge badge-orange\">" << go_c << " GO</span>"
             << "</div>"
             << "<div style=\"display:flex;flex-direction:row;\">"
             << "<button class=\"btn-cyan\" style=\"margin-right:6dp;\" data-action=\"add-zone-npc\" data-phase=\"" << EscapeXml(pid) << "\">+ NPC</button>"
             << "<button class=\"btn-blue\" data-action=\"add-zone-go\" data-phase=\"" << EscapeXml(pid) << "\">+ Object</button>"
             << "</div></div>";

        for (size_t idx : idxs) {
            if (shown >= kMaxShown) break;
            ++shown;
            const auto& s = zone_spawns_[idx];
            std::string state_cls;
            if (s.marked_delete) state_cls = " is-del";
            else if (s.is_new) state_cls = " is-new";
            else if (s.dirty) state_cls = " is-dirty";

            std::string title = s.name.empty()
                ? ((s.is_gameobject ? "Object #" : "NPC #") + std::to_string(s.entry))
                : s.name;

            html << "<div class=\"spawn-row-card" << state_cls << "\">"
                 << "<div class=\"cond-top\" style=\"margin-bottom:6dp;\">"
                 << "<div class=\"phase-card-left\">"
                 << "<span class=\"badge " << (s.is_gameobject ? "badge-orange" : "badge-cyan") << "\">" << (s.is_gameobject ? "GO" : "NPC") << "</span>"
                 << "<span style=\"font-weight:bold;color:#f0f6fc;font-size:12.5dp;\">" << EscapeXml(title) << "</span>"
                 << "<span class=\"badge badge-blue\">Entry " << s.entry << "</span>"
                 << "<span style=\"font-size:11dp;color:#8b949e;\">GUID " << s.guid << " | Z:" << s.zone_id << " A:" << s.area_id
                 << " (" << fmt1(s.pos_x) << ", " << fmt1(s.pos_y) << ", " << fmt1(s.pos_z) << ")</span>";
            if (s.marked_delete) html << "<span class=\"badge badge-red\">DELETE</span>";
            else if (s.is_new) html << "<span class=\"badge badge-green\">NEW</span>";
            else if (s.dirty) html << "<span class=\"badge badge-orange\">MODIFIED</span>";
            html << "</div>"
                 << "<div style=\"display:flex;flex-direction:row;\">"
                 << "<button class=\"btn-blue\" style=\"margin-right:5dp;\" data-action=\"dup-zone-spawn\" data-idx=\"" << idx << "\">" << EscapeXml(T("duplicate")) << "</button>";
            if (s.dirty && !s.is_new && !s.marked_delete) {
                html << "<button class=\"btn-ghost\" style=\"margin-right:5dp;\" data-action=\"revert-zone-spawn\" data-idx=\"" << idx << "\">Revert</button>";
            }
            html << "<button class=\"btn-danger\" data-action=\"del-zone-spawn\" data-idx=\"" << idx << "\">"
                 << (s.marked_delete ? "Undo Del" : EscapeXml(T("delete"))) << "</button>"
                 << "</div></div>"
                 << "<div class=\"grid-row\">"
                 << "<div class=\"field-cell\"><div class=\"field-label\">PhaseId (space-sep)</div><input type=\"text\" class=\"text\" style=\"width:160dp;\" data-input=\"zs-phaseid\" data-idx=\"" << idx << "\" value=\"" << EscapeXml(s.phase_id) << "\" /></div>"
                 << "<div class=\"field-cell\"><div class=\"field-label\">phaseMask</div><input type=\"text\" class=\"text\" style=\"width:95dp;\" data-input=\"zs-pmask\" data-idx=\"" << idx << "\" value=\"" << s.phase_mask << "\" /></div>";
            if (s.is_new) {
                html << "<div class=\"field-cell\"><div class=\"field-label\">GUID</div><input type=\"text\" class=\"text\" style=\"width:115dp;\" data-input=\"zs-guid\" data-idx=\"" << idx << "\" value=\"" << s.guid << "\" /></div>"
                     << "<div class=\"field-cell\"><div class=\"field-label\">Entry ID</div><input type=\"text\" class=\"text\" style=\"width:90dp;\" data-input=\"zs-entry\" data-idx=\"" << idx << "\" value=\"" << s.entry << "\" /></div>"
                     << "<div class=\"field-cell\"><div class=\"field-label\">Name / Note</div><input type=\"text\" class=\"text\" style=\"width:150dp;\" data-input=\"zs-name\" data-idx=\"" << idx << "\" value=\"" << EscapeXml(s.name) << "\" /></div>"
                     << "<div class=\"field-cell\"><div class=\"field-label\">Map</div><input type=\"text\" class=\"text\" style=\"width:65dp;\" data-input=\"zs-map\" data-idx=\"" << idx << "\" value=\"" << s.map << "\" /></div>"
                     << "<div class=\"field-cell\"><div class=\"field-label\">zoneId</div><input type=\"text\" class=\"text\" style=\"width:75dp;\" data-input=\"zs-zone\" data-idx=\"" << idx << "\" value=\"" << s.zone_id << "\" /></div>"
                     << "<div class=\"field-cell\"><div class=\"field-label\">areaId</div><input type=\"text\" class=\"text\" style=\"width:75dp;\" data-input=\"zs-area\" data-idx=\"" << idx << "\" value=\"" << s.area_id << "\" /></div>"
                     << "<div class=\"field-cell\"><div class=\"field-label\">X</div><input type=\"text\" class=\"text\" style=\"width:85dp;\" data-input=\"zs-x\" data-idx=\"" << idx << "\" value=\"" << fmt4(s.pos_x) << "\" /></div>"
                     << "<div class=\"field-cell\"><div class=\"field-label\">Y</div><input type=\"text\" class=\"text\" style=\"width:85dp;\" data-input=\"zs-y\" data-idx=\"" << idx << "\" value=\"" << fmt4(s.pos_y) << "\" /></div>"
                     << "<div class=\"field-cell\"><div class=\"field-label\">Z</div><input type=\"text\" class=\"text\" style=\"width:85dp;\" data-input=\"zs-z\" data-idx=\"" << idx << "\" value=\"" << fmt4(s.pos_z) << "\" /></div>"
                     << "<div class=\"field-cell\"><div class=\"field-label\">O</div><input type=\"text\" class=\"text\" style=\"width:65dp;\" data-input=\"zs-o\" data-idx=\"" << idx << "\" value=\"" << fmt4(s.orientation) << "\" /></div>"
                     << "<div class=\"field-cell\"><div class=\"field-label\">spawntimesecs</div><input type=\"text\" class=\"text\" style=\"width:90dp;\" data-input=\"zs-time\" data-idx=\"" << idx << "\" value=\"" << s.spawn_time << "\" /></div>";
            }
            html << "</div></div>";
        }
        html << "</div>";
    }
    if (matched_total > kMaxShown) {
        html << "<div class=\"msg-banner info\">Showing " << kMaxShown << " of " << matched_total << " matching spawns. Use the phase or search filter to narrow results.</div>";
    }
    return html.str();
}

void PhaserController::RenderSpawns() {
    auto* el = doc_->GetElementById("content-body");
    if (!el) return;

    int npc_total = 0, go_total = 0, mod_total = 0;
    std::set<std::string> phase_tokens;
    for (const auto& pd : phase_defs_) {
        std::istringstream iss(pd.phase_id);
        std::string tok;
        while (iss >> tok) phase_tokens.insert(tok);
    }
    for (const auto& s : zone_spawns_) {
        if (s.is_gameobject) ++go_total;
        else ++npc_total;
        if (s.is_new || s.dirty || s.marked_delete) ++mod_total;
        std::istringstream iss(s.phase_id.empty() ? "169" : s.phase_id);
        std::string tok;
        while (iss >> tok) phase_tokens.insert(tok);
    }

    std::ostringstream html;
    html << "<div class=\"glass-card module-header\">"
         << "<div class=\"module-title-col\"><div class=\"module-title\">" << EscapeXml(T("spawnsTitle")) << "</div>"
         << "<div class=\"module-sub\">" << EscapeXml(T("spawnsSub")) << "</div></div>"
         << "<div style=\"display:flex;flex-direction:row;flex-wrap:wrap;\">"
         << "<button class=\"btn-blue\" style=\"margin-right:6dp;margin-bottom:3dp;\" data-action=\"load-zone-spawns\">" << EscapeXml(T("loadZoneSpawns")) << "</button>"
         << "<button class=\"btn-cyan\" style=\"margin-right:6dp;margin-bottom:3dp;\" data-action=\"add-zone-npc\" data-phase=\"" << EscapeXml(spawn_phase_filter_) << "\">" << EscapeXml(T("addNpcSpawn")) << "</button>"
         << "<button class=\"btn-primary\" style=\"margin-right:6dp;margin-bottom:3dp;\" data-action=\"add-zone-go\" data-phase=\"" << EscapeXml(spawn_phase_filter_) << "\">" << EscapeXml(T("addGoSpawn")) << "</button>"
         << "<button class=\"btn-ghost\" style=\"margin-right:6dp;margin-bottom:3dp;\" data-action=\"add-spawnbatch\">+ Batch UPDATE</button>"
         << "<button class=\"btn-ghost\" style=\"margin-bottom:3dp;\" data-action=\"add-spellphase\">+ spell_phase</button>"
         << "</div></div>";

    html << "<div class=\"glass-card\" style=\"padding:11dp 15dp;margin-bottom:12dp;display:flex;flex-direction:column;\">"
         << "<div style=\"display:flex;flex-direction:row;flex-wrap:wrap;align-items:flex-end;justify-content:space-between;margin-bottom:6dp;\">"
         << "<div style=\"display:flex;flex-direction:row;flex-wrap:wrap;\">"
         << "<button class=\"filter-pill" << (spawn_type_filter_ == "all" ? " active" : "") << "\" data-action=\"set-spawn-type\" data-val=\"all\">" << EscapeXml(T("allTypes")) << " (" << zone_spawns_.size() << ")</button>"
         << "<button class=\"filter-pill" << (spawn_type_filter_ == "npc" ? " active" : "") << "\" data-action=\"set-spawn-type\" data-val=\"npc\">" << EscapeXml(T("npcsOnly")) << " (" << npc_total << ")</button>"
         << "<button class=\"filter-pill" << (spawn_type_filter_ == "go" ? " active" : "") << "\" data-action=\"set-spawn-type\" data-val=\"go\">" << EscapeXml(T("objectsOnly")) << " (" << go_total << ")</button>"
         << "<button class=\"filter-pill" << (spawn_type_filter_ == "modified" ? " active" : "") << "\" data-action=\"set-spawn-type\" data-val=\"modified\">" << EscapeXml(T("modifiedOnly")) << " (" << mod_total << ")</button>"
         << "</div>"
         << "<div class=\"field-cell\" style=\"margin-right:0;margin-bottom:0;\"><div class=\"field-label\">" << EscapeXml(T("filterSpawns")) << "</div>"
         << "<input type=\"text\" class=\"text\" style=\"width:240dp;\" data-input=\"spawn-search\" value=\"" << EscapeXml(spawn_search_filter_) << "\" /></div>"
         << "</div>";
    if (!phase_tokens.empty()) {
        html << "<div style=\"display:flex;flex-direction:row;flex-wrap:wrap;\">"
             << "<button class=\"filter-pill" << (spawn_phase_filter_.empty() ? " active" : "") << "\" data-action=\"set-spawn-phase\" data-val=\"\">" << EscapeXml(T("allPhases")) << "</button>";
        int pcnt = 0;
        for (const auto& tok : phase_tokens) {
            if (++pcnt > 24) break;
            html << "<button class=\"filter-pill" << (spawn_phase_filter_ == tok ? " active" : "") << "\" data-action=\"set-spawn-phase\" data-val=\"" << EscapeXml(tok) << "\">Phase " << EscapeXml(tok) << "</button>";
        }
        html << "</div>";
    }
    html << "</div>";

    html << "<div class=\"glass-card\" style=\"padding:12dp 15dp;margin-bottom:12dp;\">"
         << "<div class=\"field-label\">" << (settings_.lang == Lang::Hu ? "Creature kereső · teljes adatbázis" : "Creature search · entire database") << "</div>"
         << "<div class=\"grid-row\"><input type=\"text\" class=\"text\" style=\"width:200dp;margin-right:8dp;\" data-input=\"creature-lookup\" value=\"" << EscapeXml(creature_search_input_) << "\" />"
         << "<button class=\"btn-cyan\" style=\"margin-right:6dp;\" data-action=\"find-creature-entry\">Entry ID</button>"
         << "<button class=\"btn-blue\" data-action=\"find-creature-guid\">Spawn GUID</button>";
    if (creature_search_active_) {
        html << "<button class=\"btn-ghost\" style=\"margin-left:6dp;\" data-action=\"clear-creature-lookup\">"
             << (settings_.lang == Lang::Hu ? "Vissza a listához" : "Back to list") << "</button>";
    }
    html << "</div><div class=\"field-label\">" << (settings_.lang == Lang::Hu
        ? "Phase javítás: keresd meg a spawn GUID-ját, hasonlítsd össze egy jól működő spawnnal, majd ellenőrizd az SQL előnézetet."
        : "Phase fix: find the spawn by GUID, compare it with a working spawn, then review the SQL preview.") << "</div>";
    if (creature_search_active_ && creature_search_truncated_) {
        html << "<div class=\"field-label\">" << (settings_.lang == Lang::Hu ? "Csak az első 150 találat látszik. Pontosításhoz keress GUID alapján." : "Showing the first 150 results. Search by GUID for a specific spawn.") << "</div>";
    }
    html << "</div>";

    html << "<div id=\"spawn-list-wrap\">" << BuildSpawnsListRml() << "</div>";

    for (size_t i = 0; i < spawn_batches_.size(); ++i) {
        const auto& sb = spawn_batches_[i];
        html << "<div class=\"glass-phase phase-card\">"
             << "<div class=\"phase-card-head\">"
             << "<div class=\"phase-card-left\"><span class=\"badge badge-purple\">Spawn Phase Batch UPDATE</span><span class=\"badge badge-cyan\">" << EscapeXml(sb.table) << "</span></div>"
             << "<button class=\"btn-danger\" data-action=\"del-spawnbatch\" data-idx=\"" << i << "\">" << EscapeXml(T("delete")) << "</button></div>"
             << "<div class=\"grid-row\">"
             << "<div class=\"field-cell\"><div class=\"field-label\">Table</div><select style=\"width:140dp;\" data-input=\"sb-table\" data-idx=\"" << i << "\">";
        for (const char* tb : {"creature", "gameobject", "conversation", "eventobject"}) {
            html << "<option value=\"" << tb << "\"" << (sb.table == tb ? " selected" : "") << ">" << tb << "</option>";
        }
        html << "</select></div>"
             << "<div class=\"field-cell\"><div class=\"field-label\">Filter By</div><select style=\"width:130dp;\" data-input=\"sb-fmode\" data-idx=\"" << i << "\">"
             << "<option value=\"entry\"" << (sb.filter_mode == "entry" ? " selected" : "") << ">Entry (id IN)</option>"
             << "<option value=\"guid_list\"" << (sb.filter_mode == "guid_list" ? " selected" : "") << ">GUID List</option>"
             << "<option value=\"zone_id\"" << (sb.filter_mode == "zone_id" ? " selected" : "") << ">zoneId</option>"
             << "<option value=\"area_id\"" << (sb.filter_mode == "area_id" ? " selected" : "") << ">areaId</option>"
             << "</select></div>"
             << "<div class=\"field-cell\"><div class=\"field-label\">Filter Value(s)</div><input type=\"text\" class=\"text\" style=\"width:180dp;\" data-input=\"sb-fval\" data-idx=\"" << i << "\" placeholder=\"e.g. 12345,12346\" value=\"" << EscapeXml(sb.filter_value) << "\" /></div>"
             << "<div class=\"field-cell\"><div class=\"field-label\">PhaseId (space-sep)</div><input type=\"text\" class=\"text\" style=\"width:140dp;\" data-input=\"sb-phaseid\" data-idx=\"" << i << "\" value=\"" << EscapeXml(sb.phase_id) << "\" /></div>"
             << "<div class=\"field-cell\" style=\"margin-right:0;\"><div class=\"field-label\">phaseMask</div><input type=\"text\" class=\"text\" style=\"width:85dp;\" data-input=\"sb-pmask\" data-idx=\"" << i << "\" value=\"" << sb.phase_mask << "\" /></div>"
             << "</div></div>";
    }

    for (size_t i = 0; i < spell_phases_.size(); ++i) {
        const auto& sp = spell_phases_[i];
        html << "<div class=\"glass-card phase-card\">"
             << "<div class=\"phase-card-head\"><div class=\"phase-card-left\"><span class=\"badge badge-blue\">spell_phase</span></div>"
             << "<button class=\"btn-danger\" data-action=\"del-spellphase\" data-idx=\"" << i << "\">" << EscapeXml(T("delete")) << "</button></div>"
             << "<div class=\"grid-row\">"
             << "<div class=\"field-cell\"><div class=\"field-label\">Spell ID</div><input type=\"text\" class=\"text\" style=\"width:110dp;\" data-input=\"sp-id\" data-idx=\"" << i << "\" value=\"" << sp.spell_id << "\" /></div>"
             << "<div class=\"field-cell\"><div class=\"field-label\">phaseId</div><input type=\"text\" class=\"text\" style=\"width:110dp;\" data-input=\"sp-phase\" data-idx=\"" << i << "\" value=\"" << sp.phase_id << "\" /></div>"
             << "<div class=\"field-cell\"><div class=\"field-label\">terrainswapmap</div><input type=\"text\" class=\"text\" style=\"width:120dp;\" data-input=\"sp-swap\" data-idx=\"" << i << "\" value=\"" << sp.terrain_swap_map << "\" /></div>"
             << "<div class=\"field-cell\"><div class=\"field-label\">phasemask</div><input type=\"text\" class=\"text\" style=\"width:100dp;\" data-input=\"sp-mask\" data-idx=\"" << i << "\" value=\"" << sp.phasemask << "\" /></div>"
             << "</div></div>";
    }

    el->SetInnerRML(html.str());
}

void PhaserController::RenderTemplates() {
    auto* el = doc_->GetElementById("content-body");
    if (!el) return;

    const auto& presets = GetPhasePresets();
    std::ostringstream html;
    html << "<div class=\"glass-card module-header\">"
         << "<div class=\"module-title-col\"><div class=\"module-title\">" << EscapeXml(T("templatesTitle")) << "</div>"
         << "<div class=\"module-sub\">" << EscapeXml(T("templatesSub")) << "</div></div>"
         << "</div>"
         << "<div class=\"preset-grid\">";

    for (const auto& pr : presets) {
        const std::string& nm = (settings_.lang == Lang::Hu) ? pr.name_hu : pr.name_en;
        const std::string& ds = (settings_.lang == Lang::Hu) ? pr.desc_hu : pr.desc_en;
        html << "<div class=\"glass-card preset-card\">"
             << "<div>"
             << "<div style=\"margin-bottom:6dp;\"><span class=\"badge badge-cyan\">" << EscapeXml(pr.category) << "</span></div>"
             << "<div style=\"font-size:15dp;font-weight:bold;margin-bottom:4dp;\">" << EscapeXml(nm) << "</div>"
             << "<div style=\"font-size:12dp;color:#8b949e;margin-bottom:8dp;\">" << EscapeXml(ds) << "</div>"
             << "<div style=\"display:flex;flex-direction:row;\">"
             << "<span class=\"badge badge-blue\" style=\"margin-right:6dp;\">PhaseDefs: " << pr.phase_defs.size() << "</span>"
             << "<span class=\"badge badge-purple\" style=\"margin-right:6dp;\">Conds: " << pr.conditions.size() << "</span>"
             << "<span class=\"badge badge-orange\">Swaps: " << pr.terrain_swaps.size() << "</span>"
             << "</div></div>"
             << "<div class=\"preset-actions\">"
             << "<button class=\"btn-blue\" data-action=\"append-preset\" data-id=\"" << EscapeXml(pr.id) << "\">" << EscapeXml(T("appendPreset")) << "</button>"
             << "<button class=\"btn-primary\" data-action=\"apply-preset\" data-id=\"" << EscapeXml(pr.id) << "\">" << EscapeXml(T("applyPreset")) << "</button>"
             << "</div></div>";
    }
    html << "</div>";
    el->SetInnerRML(html.str());
}

void PhaserController::RenderSqlStudio() {
    auto* el = doc_->GetElementById("content-body");
    if (!el) return;

    auto ws = BuildWorkspaceData();
    std::string sql = GenerateFullPhasingSQL(ws, true);
    auto stmts = SplitSqlStatements(sql);

    std::ostringstream html;
    html << "<div class=\"glass-card module-header\">"
         << "<div class=\"module-title-col\"><div class=\"module-title\">" << EscapeXml(T("sqlStudioTitle")) << "</div>"
         << "<div class=\"module-sub\">" << EscapeXml(T("sqlStudioSub")) << "</div></div>"
         << "<div style=\"display:flex;flex-direction:row;\">"
         << "<button class=\"btn-blue\" style=\"margin-right:6dp;\" data-action=\"copy-sql\">" << EscapeXml(T("copy")) << "</button>"
         << "<button class=\"btn-ghost\" style=\"margin-right:6dp;\" data-action=\"export-sql\">" << EscapeXml(T("exportSql")) << "</button>"
         << "<button class=\"btn-primary\" style=\"margin-right:6dp;\" data-action=\"open-export-update\">" << EscapeXml(T("exportUpdate")) << "</button>"
         << "<button class=\"btn-exec" << ((!connected_ || stmts.empty()) ? " disabled" : "") << "\" data-action=\"ask-run-sql\">"
         << (exec_busy_ ? "..." : EscapeXml(T("runSql"))) << "</button>"
         << "</div></div>";

    if (has_exec_result_) {
        html << "<div class=\"msg-banner " << (last_exec_.ok ? "success" : "error") << "\" style=\"margin-bottom:12dp;\">"
             << "<b>" << (last_exec_.ok ? "SUCCESS: " : "ERROR: ") << "</b>" << EscapeXml(last_exec_.message);
        if (!last_exec_.failed_statement.empty()) {
            html << "<br/><span style=\"font-family:Consolas;font-size:11dp;\">" << EscapeXml(last_exec_.failed_statement) << "</span>";
        }
        html << "</div>";
    }

    html << BuildWorkspacePanelRml();
    html << "<div class=\"glass-card sql-panel\">"
         << "<div class=\"sql-code-box\">"
         << (stmts.empty() ? "<div style=\"color:#6e7681;text-align:center;padding-top:40dp;\">No phasing rows configured yet.</div>" : HighlightSqlToRml(sql))
         << "</div></div>";

    el->SetInnerRML(html.str());
}

void PhaserController::RenderModal() {
    if (!doc_) return;
    auto* root = doc_->GetElementById("modal-root");
    if (!root) return;

    if (active_modal_ == ModalType::None) {
        root->SetInnerRML("");
        return;
    }

    std::ostringstream html;
    html << "<div class=\"modal-overlay\" data-action=\"close-modal\">";

    if (active_modal_ == ModalType::Db) {
        html << "<div class=\"modal-box\" data-action=\"stop-prop\">"
             << "<div class=\"modal-header\"><div class=\"modal-title\"><span class=\"badge badge-cyan\">DB</span><span>" << EscapeXml(T("dbConnection")) << "</span></div>"
             << "<button class=\"btn-ghost\" data-action=\"close-modal\">X</button></div>"
             << "<div class=\"modal-body\">"
             << "<div class=\"form-row-2\">"
             << "<div class=\"field-cell\" style=\"margin-right:10dp;\"><div class=\"field-label\">" << EscapeXml(T("host")) << "</div><input type=\"text\" class=\"text\" style=\"width:100%;\" data-input=\"db-host\" value=\"" << EscapeXml(modal_db_.host) << "\" /></div>"
             << "<div class=\"field-cell\" style=\"margin-right:0;\"><div class=\"field-label\">" << EscapeXml(T("port")) << "</div><input type=\"text\" class=\"text\" style=\"width:100%;\" data-input=\"db-port\" value=\"" << modal_db_.port << "\" /></div>"
             << "</div><div class=\"form-row-2\">"
             << "<div class=\"field-cell\" style=\"margin-right:10dp;\"><div class=\"field-label\">" << EscapeXml(T("user")) << "</div><input type=\"text\" class=\"text\" style=\"width:100%;\" data-input=\"db-user\" value=\"" << EscapeXml(modal_db_.user) << "\" /></div>"
             << "<div class=\"field-cell\" style=\"margin-right:0;\"><div class=\"field-label\">" << EscapeXml(T("password")) << "</div><input type=\"password\" class=\"password\" style=\"width:100%;\" data-input=\"db-pass\" value=\"" << EscapeXml(modal_db_.password) << "\" /></div>"
             << "</div>"
             << "<div class=\"field-cell\" style=\"margin-right:0;\"><div class=\"field-label\">" << EscapeXml(T("dbName")) << "</div><input type=\"text\" class=\"text\" style=\"width:100%;\" data-input=\"db-name\" value=\"" << EscapeXml(modal_db_.database) << "\" /></div>";
        if (!modal_db_msg_.empty()) {
            html << "<div class=\"msg-banner " << (modal_db_ok_ ? "success" : "error") << "\">" << EscapeXml(modal_db_msg_) << "</div>";
        }
        html << "</div><div class=\"modal-footer\">"
             << "<button class=\"btn-ghost\" data-action=\"close-modal\">" << EscapeXml(T("cancel")) << "</button>"
             << "<button class=\"btn-ghost\" data-action=\"db-test\">" << (modal_db_busy_ ? "..." : "Test") << "</button>"
             << "<button class=\"btn-primary\" data-action=\"db-connect\">" << (modal_db_busy_ ? "..." : EscapeXml(T("connect"))) << "</button>"
             << "</div></div>";
    } else if (active_modal_ == ModalType::ConfirmRun) {
        auto ws = BuildWorkspaceData();
        auto stmts = SplitSqlStatements(GenerateFullPhasingSQL(ws, false));
        html << "<div class=\"modal-box\" data-action=\"stop-prop\">"
             << "<div class=\"modal-header\"><div class=\"modal-title\"><span class=\"badge badge-green\">SQL</span><span>" << EscapeXml(T("confirmRunTitle")) << "</span></div>"
             << "<button class=\"btn-ghost\" data-action=\"close-modal\">X</button></div>"
             << "<div class=\"modal-body\">"
             << "<p>" << EscapeXml(T("confirmRunText")) << "</p>"
             << "<div class=\"msg-banner success\">Statements ready: <b>" << stmts.size() << "</b> on <b>" << EscapeXml(settings_.db.database) << "@" << EscapeXml(settings_.db.host) << "</b></div>"
             << "</div><div class=\"modal-footer\">"
             << "<button class=\"btn-ghost\" data-action=\"close-modal\">" << EscapeXml(T("cancel")) << "</button>"
             << "<button class=\"btn-exec\" data-action=\"confirm-run-sql\">" << EscapeXml(T("runNow")) << "</button>"
             << "</div></div>";
    } else if (active_modal_ == ModalType::ExportUpdate) {
        std::string next_num = DetectNextHeronCoreUpdateNumber(settings_.heroncore_updates_dir);
        std::string slug = SanitizeUpdateSlug(export_slug_);
        std::string preview_name = next_num + "_world_" + slug + ".sql";
        html << "<div class=\"modal-box\" style=\"width:540dp;\" data-action=\"stop-prop\">"
             << "<div class=\"modal-header\"><div class=\"modal-title\"><span class=\"badge badge-cyan\">SQL</span><span>" << EscapeXml(T("exportUpdateTitle")) << "</span></div>"
             << "<button class=\"btn-ghost\" data-action=\"close-modal\">X</button></div>"
             << "<div class=\"modal-body\">"
             << "<div class=\"field-cell\" style=\"margin-right:0;margin-bottom:10dp;\"><div class=\"field-label\">" << EscapeXml(T("updatesDir")) << "</div>"
             << "<input type=\"text\" class=\"text\" style=\"width:100%;\" data-input=\"exp-dir\" value=\"" << EscapeXml(settings_.heroncore_updates_dir) << "\" /></div>"
             << "<div class=\"field-cell\" style=\"margin-right:0;margin-bottom:10dp;\"><div class=\"field-label\">" << EscapeXml(T("fileSlug")) << "</div>"
             << "<input type=\"text\" class=\"text\" style=\"width:100%;\" data-input=\"exp-slug\" value=\"" << EscapeXml(export_slug_) << "\" /></div>"
             << "<div class=\"field-cell\" style=\"margin-right:0;margin-bottom:10dp;\"><div class=\"field-label\">" << EscapeXml(T("headerDesc")) << "</div>"
             << "<input type=\"text\" class=\"text\" style=\"width:100%;\" data-input=\"exp-title\" placeholder=\"e.g. Gilneas phase_definitions &amp; quest gates\" value=\"" << EscapeXml(export_title_) << "\" /></div>"
             << "<div style=\"display:flex;flex-direction:row;margin-bottom:10dp;\">"
             << "<button class=\"btn-" << (export_clear_phase_area_ ? "cyan" : "ghost") << "\" style=\"flex:1;margin-right:6dp;\" data-action=\"toggle-exp-clear-pa\">"
             << EscapeXml(T("clearPhaseAreaOpt")) << ": " << (export_clear_phase_area_ ? "ON" : "OFF") << "</button>"
             << "<button class=\"btn-" << (export_include_phase_name_ ? "cyan" : "ghost") << "\" style=\"flex:1;\" data-action=\"toggle-exp-pn\">"
             << EscapeXml(T("includePhaseNameOpt")) << ": " << (export_include_phase_name_ ? "ON" : "OFF") << "</button>"
             << "</div>"
             << "<div class=\"msg-banner success\">Output file: <b>" << EscapeXml(preview_name) << "</b></div>"
             << "</div><div class=\"modal-footer\">"
             << "<button class=\"btn-ghost\" data-action=\"close-modal\">" << EscapeXml(T("cancel")) << "</button>"
             << "<button class=\"btn-primary\" data-action=\"confirm-export-update\">" << EscapeXml(T("writeUpdateFile")) << "</button>"
             << "</div></div>";
    } else if (active_modal_ == ModalType::ZoneBrowser) {
        std::string zf = ToLower(zone_picker_filter_);
        html << "<div class=\"modal-box\" style=\"width:700dp;max-height:84%;\" data-action=\"stop-prop\">"
             << "<div class=\"modal-header\"><div class=\"modal-title\"><span class=\"badge badge-cyan\">DB</span><span>" << EscapeXml(T("zoneBrowserTitle")) << " (" << db_zones_.size() << ")</span></div>"
             << "<button class=\"btn-ghost\" data-action=\"close-modal\">X</button></div>"
             << "<div class=\"modal-body\" style=\"overflow:hidden;\">"
             << "<div style=\"display:flex;flex-direction:row;margin-bottom:10dp;\">"
             << "<input type=\"text\" class=\"text\" style=\"flex:1;margin-right:8dp;\" data-input=\"zb-filter\" placeholder=\"Filter by Zone ID, Phase ID, or comment...\" value=\"" << EscapeXml(zone_picker_filter_) << "\" />"
             << "<button class=\"btn-ghost\" data-action=\"refresh-zones\">Refresh</button>"
             << "</div>"
             << "<div style=\"max-height:420dp;overflow-y:auto;\">";
        if (zones_loading_) {
            html << "<div style=\"padding:24dp;text-align:center;color:#8b949e;\">Loading zones from database...</div>";
        } else if (db_zones_.empty()) {
            html << "<div style=\"padding:24dp;text-align:center;color:#8b949e;\">Connect to database to browse existing zones.</div>";
        } else {
            for (const auto& z : db_zones_) {
                if (!zf.empty()) {
                    std::string hay = ToLower(std::to_string(z.zone_id) + " " + z.sample_phases + " " + z.sample_comment);
                    if (hay.find(zf) == std::string::npos) continue;
                }
                html << "<div class=\"popup-item\" style=\"border-bottom-width:1dp;border-bottom-color:rgba(56,72,92,70);padding:8dp 10dp;\" data-action=\"pick-zone\" data-zone=\"" << z.zone_id << "\">"
                     << "<div style=\"display:flex;flex-direction:row;align-items:center;justify-content:space-between;\">"
                     << "<div style=\"display:flex;flex-direction:row;align-items:center;\">"
                     << "<span class=\"badge badge-cyan\" style=\"margin-right:8dp;\">Zone " << z.zone_id << "</span>"
                     << "<span class=\"badge badge-purple\" style=\"margin-right:8dp;\">" << z.phase_count << " phases</span>"
                     << "<span style=\"font-size:12dp;font-weight:bold;color:#f0f6fc;\">" << EscapeXml(z.sample_comment) << "</span>"
                     << "</div>"
                     << "<span style=\"font-size:11dp;color:#56d4dd;\">Phases: " << EscapeXml(z.sample_phases) << "</span>"
                     << "</div></div>";
            }
        }
        html << "</div></div><div class=\"modal-footer\">"
             << "<button class=\"btn-ghost\" data-action=\"close-modal\">" << EscapeXml(T("close")) << "</button>"
             << "</div></div>";
    }

    html << "</div>";
    root->SetInnerRML(html.str());
}

void PhaserController::RenderPopup() {
    if (!doc_) return;
    auto* root = doc_->GetElementById("popup-root");
    if (!root) return;

    if (active_popup_ == PopupType::None) {
        root->SetInnerRML("");
        return;
    }

    std::ostringstream html;
    html << "<div class=\"popup-backdrop\" data-action=\"close-popup\">";

    if (active_popup_ == PopupType::ConditionSelect) {
        std::string f = ToLower(popup_filter_);
        html << "<div class=\"floating-popup\" style=\"left:" << popup_x_ << "dp;top:" << popup_y_ << "dp;\" data-action=\"stop-prop\">"
             << "<input type=\"text\" id=\"popup-search-input\" class=\"text\" style=\"width:100%;\" data-input=\"popup-filter\" placeholder=\"" << EscapeXml(T("filter")) << "\" value=\"" << EscapeXml(popup_filter_) << "\" />"
             << "<div class=\"popup-list\">";
        for (const auto& o : GetConditionTypes()) {
            std::string title = std::to_string(o.value) + ": " + o.label;
            if (!f.empty()) {
                std::string hay = ToLower(title + " " + o.comment);
                if (hay.find(f) == std::string::npos) continue;
            }
            bool wl = IsAllowedForPhaseDefinition(o.value);
            html << "<div class=\"popup-item" << (o.value == popup_cur_val_ ? " selected" : "") << "\" data-action=\"pick-cond\" data-val=\"" << o.value << "\">"
                 << "<div class=\"popup-item-title\">" << EscapeXml(title) << (wl ? " [PhaseDef OK]" : "") << "</div>";
            if (!o.comment.empty()) {
                html << "<div class=\"popup-item-sub\">" << EscapeXml(o.comment) << "</div>";
            }
            html << "</div>";
        }
        html << "</div></div>";
    } else if (active_popup_ == PopupType::FlagsSelect) {
        uint8_t cur_flags = (popup_index_ < phase_defs_.size()) ? phase_defs_[popup_index_].flags : 0;
        html << "<div class=\"floating-popup\" style=\"left:" << popup_x_ << "dp;top:" << popup_y_ << "dp;\" data-action=\"stop-prop\">"
             << "<div class=\"field-label\">PhasingFlags (" << static_cast<int>(cur_flags) << ")</div>"
             << "<div class=\"flags-grid\">";
        for (const auto& fl : GetPhasingFlags()) {
            bool act = (cur_flags & static_cast<uint8_t>(fl.value)) != 0;
            html << "<button class=\"flag-chip" << (act ? " active" : "") << "\" data-action=\"toggle-pd-flag\" data-val=\"" << fl.value << "\">"
                 << "<b>" << EscapeXml(fl.label) << "</b><br/><span style=\"font-size:10dp;\">" << EscapeXml(fl.comment) << "</span></button>";
        }
        html << "</div></div>";
    }

    html << "</div>";
    root->SetInnerRML(html.str());
    if (active_popup_ == PopupType::ConditionSelect) {
        if (auto* inp = doc_->GetElementById("popup-search-input")) inp->Focus();
    }
}

void PhaserController::RenderToast() {
    if (!doc_) return;
    auto* root = doc_->GetElementById("toast-root");
    if (!root) return;
    if (toast_msg_.empty()) { root->SetInnerRML(""); return; }
    root->SetInnerRML("<div class=\"toast " + toast_kind_ + "\">" + EscapeXml(toast_msg_) + "</div>");
}

void PhaserController::OnDomEvent(Rml::Event& ev) {
    auto* target = ev.GetTargetElement();
    if (!target) return;
    if (ev.GetId() == Rml::EventId::Click) {
        Rml::String action;
        if (!FindAncestorWithAttr(target, "data-action", action)) return;
        if (action == "undo-workspace" || action == "redo-workspace") {
            HandleWorkspaceAction(action);
            return;
        }
        auto before = CaptureSession();
        HandleClick(target);
        RecordWorkspaceEdit(std::move(before));
    } else if (ev.GetId() == Rml::EventId::Change) {
        auto before = CaptureSession();
        HandleInputChange(target, false);
        RecordWorkspaceEdit(std::move(before));
    } else if (ev.GetId() == Rml::EventId::Keydown) {
        int key = ev.GetParameter<int>("key_identifier", 0);
        if (key == Rml::Input::KI_RETURN || key == Rml::Input::KI_NUMPADENTER) {
            auto before = CaptureSession();
            HandleInputChange(target, true);
            RecordWorkspaceEdit(std::move(before));
        }
    }
}

void PhaserController::HandleClick(Rml::Element* target) {
    Rml::String action;
    Rml::Element* el = FindAncestorWithAttr(target, "data-action", action);
    if (!el) return;

    if (HandleWorkspaceAction(action)) return;
    if (action == "stop-prop") return;
    if (action == "close-modal") { active_modal_ = ModalType::None; RenderModal(); return; }
    if (action == "close-popup") { active_popup_ = PopupType::None; RenderPopup(); return; }

    if (action == "toggle-theme") {
        settings_.theme = (settings_.theme == Theme::Dark) ? Theme::Light : Theme::Dark;
        storage_.SaveSettings(settings_);
        ApplyBodyThemeClass();
        RenderSidebar();
        return;
    }
    if (action == "toggle-lang") {
        settings_.lang = (settings_.lang == Lang::En) ? Lang::Hu : Lang::En;
        storage_.SaveSettings(settings_);
        RenderAll();
        return;
    }
    if (action == "toggle-fullscreen") {
        if (toggle_fullscreen_) toggle_fullscreen_();
        RenderTopbar();
        return;
    }
    if (action == "nav") {
        active_module_ = static_cast<Module>(std::clamp(ParseInt(el->GetAttribute<Rml::String>("data-mod", "0")), 0, 6));
        RenderSidebar();
        RenderContent();
        return;
    }
    if (action == "open-db") {
        modal_db_ = settings_.db;
        modal_db_msg_.clear();
        active_modal_ = ModalType::Db;
        RenderModal();
        return;
    }
    if (action == "db-test") {
        DbConfig cfg = modal_db_;
        modal_db_busy_ = true;
        RenderModal();
        RunAsyncDb([this, cfg]() {
            std::string msg;
            bool ok = db_.TestConnection(cfg, msg);
            return [this, ok, msg]() {
                modal_db_busy_ = false;
                modal_db_ok_ = ok;
                modal_db_msg_ = msg;
                RenderModal();
            };
        });
        return;
    }
    if (action == "db-connect") {
        DbConfig cfg = modal_db_;
        modal_db_busy_ = true;
        RenderModal();
        RunAsyncDb([this, cfg]() {
            std::string msg;
            bool ok = db_.Connect(cfg, msg);
            return [this, ok, msg, cfg]() {
                modal_db_busy_ = false;
                modal_db_ok_ = ok;
                modal_db_msg_ = msg;
                if (ok) {
                    connected_ = true;
                    settings_.db = cfg;
                    settings_.has_saved_db = true;
                    storage_.SaveSettings(settings_);
                    active_modal_ = ModalType::None;
                    ShowToast(msg, "success");
                    RefreshZonesSummary();
                    RenderAll();
                } else {
                    RenderModal();
                }
            };
        });
        return;
    }
    if (action == "load-db") { LoadFromDbForActiveModule(); return; }
    if (action == "load-zone-btn") {
        uint32_t z = ParseU32(zone_input_str_, 0);
        if (z == 0) { ShowToast("Enter a valid Zone ID", "error"); return; }
        LoadZoneFromDb(z);
        return;
    }
    if (action == "open-zone-browser") {
        if (connected_ && db_zones_.empty() && !zones_loading_) RefreshZonesSummary();
        active_modal_ = ModalType::ZoneBrowser;
        RenderModal();
        return;
    }
    if (action == "refresh-zones") {
        if (connected_) RefreshZonesSummary();
        return;
    }
    if (action == "pick-zone") {
        uint32_t z = ParseU32(el->GetAttribute<Rml::String>("data-zone", "0"));
        active_modal_ = ModalType::None;
        RenderModal();
        if (z > 0) LoadZoneFromDb(z);
        return;
    }
    if (action == "add-phase-to-zone") { AddPhaseToActiveZone(); return; }
    if (action == "copy-sql") { CopySqlToClipboard(); return; }
    if (action == "export-sql") { ExportSqlToFile(); return; }
    if (action == "open-export-update") {
        if (export_title_.empty()) {
            export_title_ = "HeronCore World Phasing Update";
        }
        active_modal_ = ModalType::ExportUpdate;
        RenderModal();
        return;
    }
    if (action == "toggle-exp-clear-pa") { export_clear_phase_area_ = !export_clear_phase_area_; RenderModal(); if (active_module_ == Module::SqlStudio) RenderSqlStudio(); return; }
    if (action == "toggle-exp-pn") { export_include_phase_name_ = !export_include_phase_name_; RenderModal(); if (active_module_ == Module::SqlStudio) RenderSqlStudio(); return; }
    if (action == "confirm-export-update") { WriteHeronCoreUpdateFile(); return; }
    if (action == "ask-run-sql") {
        if (!connected_) { ShowToast(T("notConnected"), "error"); return; }
        active_modal_ = ModalType::ConfirmRun;
        RenderModal();
        return;
    }
    if (action == "confirm-run-sql") {
        active_modal_ = ModalType::None;
        RenderModal();
        RunGeneratedSqlOnDb();
        return;
    }
    if (action == "clear-all") {
        phase_defs_.clear();
        phase_areas_.clear();
        clear_phase_area_ids_.clear();
        terrain_swaps_.clear();
        terrain_worldmaps_.clear();
        spell_phases_.clear();
        conditions_.clear();
        zone_spawns_.clear();
        spawn_phase_filter_.clear();
        active_zone_id_ = 0;
        has_exec_result_ = false;
        RenderAll();
        return;
    }

    if (action == "jump-phase-spawns") {
        std::string raw_p = el->GetAttribute<Rml::String>("data-phase", "");
        std::istringstream piss(raw_p);
        std::string first_tok;
        piss >> first_tok;
        spawn_phase_filter_ = first_tok;
        active_module_ = Module::Spawns;
        if (zone_spawns_.empty() && connected_ && EffectiveActiveZoneId() > 0) {
            LoadZoneSpawnsFromDb(EffectiveActiveZoneId());
        }
        RenderAll();
        return;
    }
    if (action == "find-creature-entry" || action == "find-creature-guid") {
        SearchCreatureSpawns(action == "find-creature-guid");
        return;
    }
    if (action == "clear-creature-lookup") {
        if (spawns_loading_) return;
        creature_search_active_ = false;
        creature_search_guids_.clear();
        RenderSpawns();
        return;
    }
    if (action == "load-zone-spawns") {
        uint32_t z = EffectiveActiveZoneId();
        if (z == 0 && phase_defs_.empty()) {
            ShowToast("Select or load a Zone first", "error");
            return;
        }
        LoadZoneSpawnsFromDb(z);
        return;
    }
    if (action == "add-zone-npc") {
        std::string pid = el->GetAttribute<Rml::String>("data-phase", "");
        AddNewZoneSpawn(false, pid);
        return;
    }
    if (action == "add-zone-go") {
        std::string pid = el->GetAttribute<Rml::String>("data-phase", "");
        AddNewZoneSpawn(true, pid);
        return;
    }
    if (action == "set-spawn-type") {
        spawn_type_filter_ = el->GetAttribute<Rml::String>("data-val", "all");
        RenderSpawns();
        return;
    }
    if (action == "set-spawn-phase") {
        spawn_phase_filter_ = el->GetAttribute<Rml::String>("data-val", "");
        RenderSpawns();
        return;
    }

    size_t idx = static_cast<size_t>(ParseInt(el->GetAttribute<Rml::String>("data-idx", "0")));
    auto pd_key = [](const PhaseDefinitionRow& pd) -> uint64_t {
        return (static_cast<uint64_t>(pd.zone_id) << 16) | static_cast<uint64_t>(pd.entry);
    };
    if (action == "expand-all-pd") {
        for (const auto& p : phase_defs_) expanded_phase_defs_.insert(pd_key(p));
        RenderPhaseDefs();
        return;
    }
    if (action == "collapse-all-pd") {
        expanded_phase_defs_.clear();
        RenderPhaseDefs();
        return;
    }
    if (action == "toggle-pd-exp" && idx < phase_defs_.size()) {
        uint64_t k = pd_key(phase_defs_[idx]);
        if (expanded_phase_defs_.count(k)) expanded_phase_defs_.erase(k);
        else expanded_phase_defs_.insert(k);
        RenderPhaseDefs();
        return;
    }
    if (action == "add-phasedef") {
        uint16_t next_e = 1;
        for (const auto& p : phase_defs_) if (p.entry >= next_e) next_e = static_cast<uint16_t>(p.entry + 1);
        PhaseDefinitionRow nr{8490, next_e, 0, "1001", 0, 0, 0, 0, "New Zone Phase"};
        expanded_phase_defs_.insert(pd_key(nr));
        phase_defs_.push_back(std::move(nr));
        RenderAll();
        return;
    }
    if (action == "del-phasedef" && idx < phase_defs_.size()) {
        phase_defs_.erase(phase_defs_.begin() + static_cast<ptrdiff_t>(idx));
        RenderAll();
        return;
    }
    if (action == "dup-phasedef" && idx < phase_defs_.size()) {
        DuplicatePhaseDef(idx);
        return;
    }
    if (action == "add-pd-cond" && idx < phase_defs_.size()) {
        const auto& pd = phase_defs_[idx];
        conditions_.push_back({23, pd.zone_id, static_cast<int32_t>(pd.entry), 0, 0, 8, 0, 0, 0, 0, false, 0, "", "Phase condition"});
        RenderAll();
        return;
    }
    if (action == "add-pd-cond-group" && idx < phase_defs_.size()) {
        const auto& pd = phase_defs_[idx];
        uint32_t eg = ParseU32(el->GetAttribute<Rml::String>("data-elsegroup", "0"), 0);
        conditions_.push_back({23, pd.zone_id, static_cast<int32_t>(pd.entry), 0, eg, 8, 0, 0, 0, 0, false, 0, "", "Phase condition"});
        RenderAll();
        return;
    }
    if (action == "add-pd-or-group" && idx < phase_defs_.size()) {
        const auto& pd = phase_defs_[idx];
        uint32_t max_eg = 0;
        bool any = false;
        for (const auto& c : conditions_) {
            if (c.source_type == 23 && c.source_group == pd.zone_id && c.source_entry == static_cast<int32_t>(pd.entry)) {
                if (!any || c.else_group > max_eg) max_eg = c.else_group;
                any = true;
            }
        }
        uint32_t new_eg = any ? (max_eg + 1) : 0;
        conditions_.push_back({23, pd.zone_id, static_cast<int32_t>(pd.entry), 0, new_eg, 8, 0, 0, 0, 0, false, 0, "", "OR condition group"});
        RenderAll();
        return;
    }
    if (action == "quick-gate" && idx < phase_defs_.size()) {
        AddQuickGate(idx, el->GetAttribute<Rml::String>("data-gate", ""));
        return;
    }
    if (action == "open-pd-flags" && idx < phase_defs_.size()) {
        int x = 100, y = 100, b = 130;
        GetElementScreenRect(el, x, y, b);
        popup_x_ = std::min(x, std::max(10, context_->GetDimensions().x - 370));
        popup_y_ = b + 4;
        popup_index_ = idx;
        active_popup_ = PopupType::FlagsSelect;
        RenderPopup();
        return;
    }
    if (action == "toggle-pd-flag" && popup_index_ < phase_defs_.size()) {
        uint8_t bit = static_cast<uint8_t>(ParseU32(el->GetAttribute<Rml::String>("data-val", "0")));
        phase_defs_[popup_index_].flags ^= bit;
        RenderPopup();
        RenderPhaseDefs();
        RenderTopbar();
        return;
    }

    if (action == "add-phasearea") { phase_areas_.push_back({8717, 169, "Area phase", false}); RenderAll(); return; }
    if (action == "del-phasearea" && idx < phase_areas_.size()) {
        clear_phase_area_ids_.insert(phase_areas_[idx].area_id);
        phase_areas_.erase(phase_areas_.begin() + static_cast<ptrdiff_t>(idx));
        RenderAll(); return;
    }
    if (action == "toggle-pa-disabled" && idx < phase_areas_.size()) { phase_areas_[idx].disabled = !phase_areas_[idx].disabled; RenderAll(); return; }
    if (action == "convert-area" && idx < phase_areas_.size()) { ConvertAreaToPhaseDef(idx); return; }

    if (action == "add-tswap") { terrain_swaps_.push_back({1643, 1945, "Terrain Swap"}); RenderAll(); return; }
    if (action == "del-tswap" && idx < terrain_swaps_.size()) { terrain_swaps_.erase(terrain_swaps_.begin() + static_cast<ptrdiff_t>(idx)); RenderAll(); return; }
    if (action == "add-tworld") { terrain_worldmaps_.push_back({1945, 1161, "WorldMap Swap"}); RenderAll(); return; }
    if (action == "del-tworld" && idx < terrain_worldmaps_.size()) { terrain_worldmaps_.erase(terrain_worldmaps_.begin() + static_cast<ptrdiff_t>(idx)); RenderAll(); return; }
    if (action == "add-ts-cond") { conditions_.push_back({35, 0, 1945, 0, 0, 8, 0, 0, 0, 0, false, 0, "", "Terrain swap condition"}); RenderAll(); return; }

    if (action == "toggle-create-pn") {
        settings_.create_phase_name_table = !settings_.create_phase_name_table;
        storage_.SaveSettings(settings_);
        RenderPhaseNames();
        return;
    }
    if (action == "add-pname") { phase_names_.push_back({1001, "Custom Phase"}); storage_.SavePhaseNames(phase_names_); RenderAll(); return; }
    if (action == "del-pname" && idx < phase_names_.size()) { phase_names_.erase(phase_names_.begin() + static_cast<ptrdiff_t>(idx)); storage_.SavePhaseNames(phase_names_); RenderAll(); return; }

    if (action == "add-spawnbatch") { spawn_batches_.push_back(SpawnPhaseBatch{}); RenderAll(); return; }
    if (action == "del-spawnbatch" && idx < spawn_batches_.size()) { spawn_batches_.erase(spawn_batches_.begin() + static_cast<ptrdiff_t>(idx)); RenderAll(); return; }
    if (action == "dup-zone-spawn" && idx < zone_spawns_.size()) { DuplicateZoneSpawn(idx); return; }
    if (action == "revert-zone-spawn" && idx < zone_spawns_.size()) {
        auto& s = zone_spawns_[idx];
        s.phase_id = s.orig_phase_id;
        s.phase_mask = s.orig_phase_mask;
        s.dirty = false;
        s.marked_delete = false;
        RenderAll();
        return;
    }
    if (action == "del-zone-spawn" && idx < zone_spawns_.size()) {
        if (zone_spawns_[idx].is_new) {
            zone_spawns_.erase(zone_spawns_.begin() + static_cast<ptrdiff_t>(idx));
        } else {
            zone_spawns_[idx].marked_delete = !zone_spawns_[idx].marked_delete;
        }
        RenderAll();
        return;
    }
    if (action == "add-spellphase") { spell_phases_.push_back({74391, 0, 0, 2407}); RenderAll(); return; }
    if (action == "del-spellphase" && idx < spell_phases_.size()) { spell_phases_.erase(spell_phases_.begin() + static_cast<ptrdiff_t>(idx)); RenderAll(); return; }

    if (action == "del-cond" && idx < conditions_.size()) { conditions_.erase(conditions_.begin() + static_cast<ptrdiff_t>(idx)); RenderAll(); return; }
    if (action == "toggle-cond-neg" && idx < conditions_.size()) { conditions_[idx].negative = !conditions_[idx].negative; RenderContent(); RenderTopbar(); return; }

    if (action == "open-cond-select" && idx < conditions_.size()) {
        int x = 100, y = 100, b = 130;
        GetElementScreenRect(el, x, y, b);
        int wh = context_->GetDimensions().y;
        popup_x_ = std::min(x, std::max(10, context_->GetDimensions().x - 370));
        popup_y_ = (b + 360 > wh) ? std::max(10, y - 360) : (b + 4);
        popup_index_ = idx;
        popup_cur_val_ = ParseInt(el->GetAttribute<Rml::String>("data-val", "0"));
        popup_filter_.clear();
        active_popup_ = PopupType::ConditionSelect;
        RenderPopup();
        return;
    }
    if (action == "pick-cond" && popup_index_ < conditions_.size()) {
        conditions_[popup_index_].condition_type = ParseInt(el->GetAttribute<Rml::String>("data-val", "8"));
        active_popup_ = PopupType::None;
        RenderPopup();
        RenderContent();
        RenderTopbar();
        return;
    }

    if (action == "apply-preset") { ApplyPreset(el->GetAttribute<Rml::String>("data-id", ""), false); return; }
    if (action == "append-preset") { ApplyPreset(el->GetAttribute<Rml::String>("data-id", ""), true); return; }
}

void PhaserController::HandleInputChange(Rml::Element* target, bool from_enter) {
    Rml::String input_id;
    Rml::Element* el = FindAncestorWithAttr(target, "data-input", input_id);
    if (!el) return;
    auto* ctrl = rmlui_dynamic_cast<Rml::ElementFormControl*>(el);
    if (!ctrl) return;
    std::string val = ctrl->GetValue();

    if (input_id == "creature-lookup") {
        creature_search_input_ = val;
        if (from_enter) SearchCreatureSpawns(false);
        return;
    }
    if (input_id == "sim-zone") { sim_zone_ = val; return; }
    if (input_id == "sim-area") { sim_area_ = val; return; }
    if (input_id == "sim-map") { sim_map_ = val; return; }
    if (input_id == "sim-level") { sim_level_ = val; return; }
    if (input_id == "sim-quests") { sim_quests_ = val; return; }
    if (input_id == "sim-auras") { sim_auras_ = val; return; }
    if (input_id == "db-filter") { db_filter_ = val; if (from_enter) LoadFromDbForActiveModule(); return; }
    if (input_id == "popup-filter") { popup_filter_ = val; RenderPopup(); return; }
    if (input_id == "db-host") { modal_db_.host = val; return; }
    if (input_id == "db-port") { modal_db_.port = static_cast<uint16_t>(ParseInt(val, 3306)); return; }
    if (input_id == "db-user") { modal_db_.user = val; return; }
    if (input_id == "db-pass") { modal_db_.password = val; return; }
    if (input_id == "db-name") { modal_db_.database = val; return; }
    if (input_id == "exp-dir") { settings_.heroncore_updates_dir = val; storage_.SaveSettings(settings_); RenderModal(); return; }
    if (input_id == "exp-slug") { export_slug_ = val; RenderModal(); return; }
    if (input_id == "exp-title") { export_title_ = val; return; }
    if (input_id == "zone-id-inp") {
        zone_input_str_ = val;
        if (from_enter) {
            uint32_t z = ParseU32(val, 0);
            if (z > 0) LoadZoneFromDb(z);
        }
        return;
    }
    if (input_id == "pd-list-filter") { phase_list_filter_ = val; if (from_enter) RenderPhaseDefs(); return; }
    if (input_id == "zb-filter") { zone_picker_filter_ = val; RenderModal(); return; }
    if (input_id == "sb-zone-filter") {
        sidebar_zone_filter_ = val;
        if (auto* zlist = doc_->GetElementById("sb-zone-list")) {
            zlist->SetInnerRML(BuildSidebarZoneListRml());
        }
        return;
    }
    if (input_id == "spawn-search") {
        spawn_search_filter_ = val;
        if (auto* wrap = doc_->GetElementById("spawn-list-wrap")) {
            wrap->SetInnerRML(BuildSpawnsListRml());
        }
        return;
    }

    size_t idx = static_cast<size_t>(ParseInt(el->GetAttribute<Rml::String>("data-idx", "0")));
    if (input_id == "pd-zone" && idx < phase_defs_.size()) {
        uint32_t old_z = phase_defs_[idx].zone_id;
        uint32_t new_z = ParseU32(val);
        phase_defs_[idx].zone_id = new_z;
        for (auto& c : conditions_) {
            if (c.source_type == 23 && c.source_group == old_z && c.source_entry == static_cast<int32_t>(phase_defs_[idx].entry)) c.source_group = new_z;
        }
        RenderTopbar();
        return;
    }
    if (input_id == "pd-entry" && idx < phase_defs_.size()) {
        uint16_t old_e = phase_defs_[idx].entry;
        uint16_t new_e = static_cast<uint16_t>(ParseU32(val, 1));
        phase_defs_[idx].entry = new_e;
        for (auto& c : conditions_) {
            if (c.source_type == 23 && c.source_group == phase_defs_[idx].zone_id && c.source_entry == static_cast<int32_t>(old_e)) c.source_entry = new_e;
        }
        RenderTopbar();
        return;
    }
    if (input_id == "pd-phaseid" && idx < phase_defs_.size()) { phase_defs_[idx].phase_id = val; return; }
    if (input_id == "pd-preload" && idx < phase_defs_.size()) { phase_defs_[idx].preload_map_id = static_cast<uint16_t>(ParseU32(val)); return; }
    if (input_id == "pd-wma" && idx < phase_defs_.size()) { phase_defs_[idx].ui_worldmap_area_id = static_cast<uint16_t>(ParseU32(val)); return; }
    if (input_id == "pd-comment" && idx < phase_defs_.size()) { phase_defs_[idx].comment = val; return; }

    if (input_id == "pa-area" && idx < phase_areas_.size()) { phase_areas_[idx].area_id = ParseU32(val); return; }
    if (input_id == "pa-phase" && idx < phase_areas_.size()) { phase_areas_[idx].phase_id = ParseU32(val); return; }
    if (input_id == "pa-comment" && idx < phase_areas_.size()) { phase_areas_[idx].comment = val; return; }

    if (input_id == "ts-map" && idx < terrain_swaps_.size()) { terrain_swaps_[idx].map_id = ParseU32(val); return; }
    if (input_id == "ts-swap" && idx < terrain_swaps_.size()) { terrain_swaps_[idx].terrain_swap_map = ParseU32(val); return; }
    if (input_id == "ts-comment" && idx < terrain_swaps_.size()) { terrain_swaps_[idx].comment = val; return; }
    if (input_id == "tw-swap" && idx < terrain_worldmaps_.size()) { terrain_worldmaps_[idx].terrain_swap_map = ParseU32(val); return; }
    if (input_id == "tw-area" && idx < terrain_worldmaps_.size()) { terrain_worldmaps_[idx].world_map_area = ParseU32(val); return; }
    if (input_id == "tw-comment" && idx < terrain_worldmaps_.size()) { terrain_worldmaps_[idx].comment = val; return; }

    if (input_id == "pn-id" && idx < phase_names_.size()) { phase_names_[idx].id = ParseU32(val); storage_.SavePhaseNames(phase_names_); return; }
    if (input_id == "pn-name" && idx < phase_names_.size()) { phase_names_[idx].name = val; storage_.SavePhaseNames(phase_names_); return; }

    if (input_id == "sb-table" && idx < spawn_batches_.size()) { spawn_batches_[idx].table = val; RenderTopbar(); return; }
    if (input_id == "sb-fmode" && idx < spawn_batches_.size()) { spawn_batches_[idx].filter_mode = val; RenderTopbar(); return; }
    if (input_id == "sb-fval" && idx < spawn_batches_.size()) { spawn_batches_[idx].filter_value = val; RenderTopbar(); return; }
    if (input_id == "sb-phaseid" && idx < spawn_batches_.size()) { spawn_batches_[idx].phase_id = val; return; }
    if (input_id == "sb-pmask" && idx < spawn_batches_.size()) { spawn_batches_[idx].phase_mask = ParseU32(val, 1); return; }

    if (idx < zone_spawns_.size()) {
        auto& zs = zone_spawns_[idx];
        auto refresh_zs = [&]() {
            if (!zs.is_new) {
                zs.dirty = (zs.phase_id != zs.orig_phase_id || zs.phase_mask != zs.orig_phase_mask);
            }
            RenderTopbar();
            if (from_enter) RenderSpawns();
        };
        if (input_id == "zs-phaseid") { zs.phase_id = val; refresh_zs(); return; }
        if (input_id == "zs-pmask") { zs.phase_mask = ParseU32(val, 1); refresh_zs(); return; }
        if (input_id == "zs-guid") { zs.guid = ParseU64(val, zs.guid); refresh_zs(); return; }
        if (input_id == "zs-entry") { zs.entry = ParseU32(val, 0); refresh_zs(); return; }
        if (input_id == "zs-name") { zs.name = val; return; }
        if (input_id == "zs-map") { zs.map = static_cast<uint16_t>(ParseU32(val, 0)); refresh_zs(); return; }
        if (input_id == "zs-zone") { zs.zone_id = ParseU32(val, 0); refresh_zs(); return; }
        if (input_id == "zs-area") { zs.area_id = ParseU32(val, 0); refresh_zs(); return; }
        if (input_id == "zs-x") { zs.pos_x = ParseFloat(val, 0.0f); refresh_zs(); return; }
        if (input_id == "zs-y") { zs.pos_y = ParseFloat(val, 0.0f); refresh_zs(); return; }
        if (input_id == "zs-z") { zs.pos_z = ParseFloat(val, 0.0f); refresh_zs(); return; }
        if (input_id == "zs-o") { zs.orientation = ParseFloat(val, 0.0f); refresh_zs(); return; }
        if (input_id == "zs-time") { zs.spawn_time = ParseInt(val, 300); refresh_zs(); return; }
    }

    if (input_id == "sp-id" && idx < spell_phases_.size()) { spell_phases_[idx].spell_id = ParseU32(val); return; }
    if (input_id == "sp-phase" && idx < spell_phases_.size()) { spell_phases_[idx].phase_id = ParseInt(val); return; }
    if (input_id == "sp-swap" && idx < spell_phases_.size()) { spell_phases_[idx].terrain_swap_map = static_cast<uint16_t>(ParseU32(val)); return; }
    if (input_id == "sp-mask" && idx < spell_phases_.size()) { spell_phases_[idx].phasemask = ParseU32(val); return; }

    if (idx < conditions_.size()) {
        auto& c = conditions_[idx];
        if (input_id == "c-else") c.else_group = ParseU32(val);
        else if (input_id == "c-entry") c.source_entry = ParseInt(val);
        else if (input_id == "c-v1") c.value1 = ParseInt(val);
        else if (input_id == "c-v2") c.value2 = ParseInt(val);
        else if (input_id == "c-v3") c.value3 = ParseInt(val);
        else if (input_id == "c-comment") c.comment = val;
    }
}

void PhaserController::LoadFromDbForActiveModule() {
    if (!connected_) { ShowToast(T("notConnected"), "error"); return; }
    std::string filt = db_filter_;
    Module mod = active_module_;

    RunAsyncDb([this, filt, mod]() -> std::function<void()> {
        std::string err;
        if (mod == Module::PhaseArea) {
            std::vector<PhaseAreaRow> areas;
            bool ok = db_.LoadPhaseAreas(filt, areas, err);
            return [this, ok, err, areas]() mutable {
                if (!ok) { ShowToast(err, "error"); return; }
                phase_areas_ = std::move(areas);
                RenderAll();
                ShowToast("Loaded " + std::to_string(phase_areas_.size()) + " phase_area rows", "success");
            };
        } else if (mod == Module::Terrain) {
            std::vector<TerrainSwapDefaultRow> sw;
            std::vector<TerrainWorldMapRow> wm;
            std::vector<PhaseConditionRow> conds;
            bool ok = db_.LoadTerrainSwaps(sw, wm, conds, err);
            return [this, ok, err, sw, wm, conds]() mutable {
                if (!ok) { ShowToast(err, "error"); return; }
                terrain_swaps_ = std::move(sw);
                terrain_worldmaps_ = std::move(wm);
                conditions_.erase(std::remove_if(conditions_.begin(), conditions_.end(), [](const PhaseConditionRow& c) { return c.source_type == 35; }), conditions_.end());
                conditions_.insert(conditions_.end(), conds.begin(), conds.end());
                RenderAll();
                ShowToast("Loaded " + std::to_string(terrain_swaps_.size()) + " terrain swaps", "success");
            };
        } else if (mod == Module::PhaseNames) {
            std::vector<PhaseNameRow> names;
            bool exists = false;
            bool ok = db_.LoadPhaseNames(names, exists, err);
            return [this, ok, err, names, exists]() mutable {
                if (!ok) { ShowToast(err, "error"); return; }
                phase_name_table_exists_ = exists;
                if (exists && !names.empty()) {
                    phase_names_ = std::move(names);
                    storage_.SavePhaseNames(phase_names_);
                    ShowToast("Loaded " + std::to_string(phase_names_.size()) + " phase_name rows", "success");
                } else {
                    ShowToast("phase_name table not in DB (using local registry)", "info");
                }
                RenderAll();
            };
        } else if (mod == Module::Spawns) {
            if (EffectiveActiveZoneId() > 0 || !phase_defs_.empty()) {
                LoadZoneSpawnsFromDb(EffectiveActiveZoneId());
            }
            std::vector<SpellPhaseRow> sp;
            bool ok = db_.LoadSpellPhases(sp, err);
            return [this, ok, err, sp]() mutable {
                if (!ok) { ShowToast(err, "error"); return; }
                spell_phases_ = std::move(sp);
                RenderAll();
                ShowToast("Loaded " + std::to_string(spell_phases_.size()) + " spell_phase rows", "success");
            };
        } else {
            std::vector<PhaseDefinitionRow> defs;
            std::vector<PhaseConditionRow> conds;
            bool ok = db_.LoadPhaseDefinitions(filt, defs, conds, err);
            return [this, ok, err, defs, conds]() mutable {
                if (!ok) { ShowToast(err, "error"); return; }
                phase_defs_ = std::move(defs);
                expanded_phase_defs_.clear();
                if (phase_defs_.size() <= 15) {
                    for (const auto& p : phase_defs_) {
                        expanded_phase_defs_.insert((static_cast<uint64_t>(p.zone_id) << 16) | static_cast<uint64_t>(p.entry));
                    }
                }
                conditions_.erase(std::remove_if(conditions_.begin(), conditions_.end(), [](const PhaseConditionRow& c) { return c.source_type == 23; }), conditions_.end());
                conditions_.insert(conditions_.end(), conds.begin(), conds.end());
                RenderAll();
                ShowToast("Loaded " + std::to_string(phase_defs_.size()) + " phase_definitions + " + std::to_string(conds.size()) + " conditions", "success");
            };
        }
    });
}

void PhaserController::ApplyPreset(const std::string& preset_id, bool append) {
    for (const auto& pr : GetPhasePresets()) {
        if (pr.id != preset_id) continue;
        if (!append) {
            phase_defs_ = pr.phase_defs;
            phase_areas_ = pr.phase_areas;
            terrain_swaps_ = pr.terrain_swaps;
            terrain_worldmaps_ = pr.terrain_worldmaps;
            conditions_ = pr.conditions;
        } else {
            phase_defs_.insert(phase_defs_.end(), pr.phase_defs.begin(), pr.phase_defs.end());
            phase_areas_.insert(phase_areas_.end(), pr.phase_areas.begin(), pr.phase_areas.end());
            terrain_swaps_.insert(terrain_swaps_.end(), pr.terrain_swaps.begin(), pr.terrain_swaps.end());
            terrain_worldmaps_.insert(terrain_worldmaps_.end(), pr.terrain_worldmaps.begin(), pr.terrain_worldmaps.end());
            conditions_.insert(conditions_.end(), pr.conditions.begin(), pr.conditions.end());
        }
        for (const auto& pn : pr.phase_names) {
            bool found = false;
            for (const auto& ex : phase_names_) if (ex.id == pn.id) { found = true; break; }
            if (!found) phase_names_.push_back(pn);
        }
        storage_.SavePhaseNames(phase_names_);
        if (!append) expanded_phase_defs_.clear();
        for (const auto& pd : pr.phase_defs) {
            expanded_phase_defs_.insert((static_cast<uint64_t>(pd.zone_id) << 16) | static_cast<uint64_t>(pd.entry));
        }
        active_module_ = !pr.phase_defs.empty() ? Module::PhaseDefs : (!pr.terrain_swaps.empty() ? Module::Terrain : Module::PhaseArea);
        RenderAll();
        ShowToast("Preset applied", "success");
        return;
    }
}

void PhaserController::ConvertAreaToPhaseDef(size_t area_idx) {
    if (area_idx >= phase_areas_.size()) return;
    const auto& pa = phase_areas_[area_idx];
    uint16_t next_e = 1;
    for (const auto& pd : phase_defs_) if (pd.zone_id == pa.area_id && pd.entry >= next_e) next_e = static_cast<uint16_t>(pd.entry + 1);
    phase_defs_.push_back({pa.area_id, next_e, 0, std::to_string(pa.phase_id), 0, 0, 0, 0, pa.comment + " (converted from phase_area)"});
    expanded_phase_defs_.insert((static_cast<uint64_t>(pa.area_id) << 16) | static_cast<uint64_t>(next_e));
    conditions_.push_back({23, pa.area_id, static_cast<int32_t>(next_e), 0, 0, 8, 0, 0, 0, 0, false, 0, "", "Condition for converted phase_area"});
    active_module_ = Module::PhaseDefs;
    RenderAll();
    ShowToast("Converted phase_area to conditional phase_definitions", "success");
}

void PhaserController::AddQuickGate(size_t pd_idx, const std::string& kind) {
    if (pd_idx >= phase_defs_.size()) return;
    const auto& pd = phase_defs_[pd_idx];
    std::string pfx = "Zone " + std::to_string(pd.zone_id) + " Phase " + pd.phase_id + " - ";
    if (kind == "before_quest") {
        conditions_.push_back({23, pd.zone_id, static_cast<int32_t>(pd.entry), 0, 0, 14, 0, 50000, 0, 0, false, 0, "", pfx + "Quest No Status"});
    } else if (kind == "active_quest") {
        conditions_.push_back({23, pd.zone_id, static_cast<int32_t>(pd.entry), 0, 0, 9, 0, 50000, 0, 0, false, 0, "", pfx + "Quest Active"});
    } else if (kind == "after_quest") {
        conditions_.push_back({23, pd.zone_id, static_cast<int32_t>(pd.entry), 0, 0, 8, 0, 50000, 0, 0, false, 0, "", pfx + "Quest Rewarded"});
    } else if (kind == "quest_window") {
        conditions_.push_back({23, pd.zone_id, static_cast<int32_t>(pd.entry), 0, 0, 8, 0, 50000, 0, 0, false, 0, "", pfx + "Start Quest Rewarded"});
        conditions_.push_back({23, pd.zone_id, static_cast<int32_t>(pd.entry), 0, 0, 8, 0, 50001, 0, 0, true,  0, "", pfx + "End Quest Not Rewarded"});
    } else if (kind == "aura") {
        conditions_.push_back({23, pd.zone_id, static_cast<int32_t>(pd.entry), 0, 0, 1, 0, 100000, 0, 0, false, 0, "", pfx + "Has Aura"});
    }
    RenderAll();
}

void PhaserController::RunGeneratedSqlOnDb() {
    if (!connected_) { ShowToast(T("notConnected"), "error"); return; }
    auto ws = BuildWorkspaceData();
    std::string sql = GenerateFullPhasingSQL(ws, false);
    exec_busy_ = true;
    active_module_ = Module::SqlStudio;
    RenderSqlStudio();

    RunAsyncDb([this, sql]() -> std::function<void()> {
        SqlExecResult res = db_.ExecuteSqlBatch(sql);
        return [this, res]() mutable {
            exec_busy_ = false;
            last_exec_ = std::move(res);
            has_exec_result_ = true;
            RenderSqlStudio();
            ShowToast(last_exec_.message, last_exec_.ok ? "success" : "error");
        };
    });
}

void PhaserController::ExportSqlToFile() {
    auto ws = BuildWorkspaceData();
    std::string sql = GenerateFullPhasingSQL(ws, true);
    if (SplitSqlStatements(sql).empty()) { ShowToast("Nothing to export", "error"); return; }
    std::string path = SaveFileDialogSql("heroncore_phasing.sql");
    if (path.empty()) return;
    std::string err;
    if (WriteTextFileUtf8(path, sql, err)) ShowToast("Exported -> " + path, "success");
    else ShowToast(err, "error");
}

void PhaserController::WriteHeronCoreUpdateFile() {
    auto ws = BuildWorkspaceData();
    std::string sql = GenerateFullPhasingSQL(ws, true);
    if (SplitSqlStatements(sql).empty()) { ShowToast("Nothing to export", "error"); return; }
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path dir(settings_.heroncore_updates_dir);
    if (!fs::exists(dir, ec)) {
        fs::create_directories(dir, ec);
    }
    std::string next_num = DetectNextHeronCoreUpdateNumber(settings_.heroncore_updates_dir);
    std::string filename = next_num + "_world_" + SanitizeUpdateSlug(export_slug_) + ".sql";
    std::string full_path = (dir / filename).string();
    std::string err;
    if (WriteTextFileUtf8(full_path, sql, err)) {
        active_modal_ = ModalType::None;
        RenderModal();
        ShowToast("Saved update -> " + filename, "success");
    } else {
        ShowToast(err, "error");
    }
}

void PhaserController::CopySqlToClipboard() {
    auto ws = BuildWorkspaceData();
    std::string sql = GenerateFullPhasingSQL(ws, true);
    if (SetClipboardTextUtf8(sql)) ShowToast(T("copied"), "success");
}

void PhaserController::RefreshZonesSummary() {
    if (!connected_) return;
    zones_loading_ = true;
    if (active_modal_ == ModalType::ZoneBrowser) RenderModal();
    RunAsyncDb([this]() -> std::function<void()> {
        std::vector<ZonePhaseSummary> zones;
        std::string err;
        bool ok = db_.LoadZonesSummary(zones, err);
        return [this, ok, err, zones]() mutable {
            zones_loading_ = false;
            if (ok) {
                db_zones_ = std::move(zones);
                RenderSidebar();
                RenderTopbar();
                RenderPhaseDefs();
                if (active_modal_ == ModalType::ZoneBrowser) RenderModal();
            } else {
                ShowToast(err, "error");
                if (active_modal_ == ModalType::ZoneBrowser) RenderModal();
            }
        };
    });
}

void PhaserController::LoadZoneFromDb(uint32_t zone_id) {
    if (!connected_) { ShowToast(T("notConnected"), "error"); return; }
    RunAsyncDb([this, zone_id]() -> std::function<void()> {
        std::vector<PhaseDefinitionRow> defs;
        std::vector<PhaseConditionRow> conds;
        std::vector<PhaseAreaRow> areas;
        std::string err;
        bool ok = db_.LoadZoneExact(zone_id, defs, conds, areas, err);
        return [this, ok, err, zone_id, defs, conds, areas]() mutable {
            if (!ok) { ShowToast(err, "error"); return; }
            zone_baseline_.db_zone = zone_id;
            zone_baseline_.db_defs = defs;
            zone_baseline_.db_conditions = conds;
            zone_baseline_.db_areas = areas;
            undo_.clear();
            redo_.clear();
            project_status_.clear();
            active_zone_id_ = zone_id;
            zone_input_str_ = std::to_string(zone_id);
            phase_list_filter_.clear();
            spawn_phase_filter_.clear();
            phase_defs_ = std::move(defs);
            expanded_phase_defs_.clear();
            if (phase_defs_.size() <= 15) {
                for (const auto& p : phase_defs_) {
                    expanded_phase_defs_.insert((static_cast<uint64_t>(p.zone_id) << 16) | static_cast<uint64_t>(p.entry));
                }
            }
            conditions_.erase(std::remove_if(conditions_.begin(), conditions_.end(), [](const PhaseConditionRow& c) { return c.source_type == 23; }), conditions_.end());
            conditions_.insert(conditions_.end(), conds.begin(), conds.end());
            if (!areas.empty()) {
                phase_areas_ = std::move(areas);
            }
            export_slug_ = "zone_" + std::to_string(zone_id) + "_phases";
            export_title_ = "Zone " + std::to_string(zone_id) + " - phase_definitions and quest gates";
            active_module_ = Module::PhaseDefs;
            RenderAll();
            LoadZoneSpawnsFromDb(zone_id);
            ShowToast("Loaded Zone " + std::to_string(zone_id) + ": " + std::to_string(phase_defs_.size()) + " phases, " + std::to_string(conds.size()) + " conditions", "success");
        };
    });
}

void PhaserController::SearchCreatureSpawns(bool by_guid) {
    if (spawns_loading_) return;
    if (!connected_) { ShowToast(T("notConnected"), "error"); return; }
    const auto first = creature_search_input_.find_first_not_of(" \t\r\n");
    const auto last = creature_search_input_.find_last_not_of(" \t\r\n");
    const std::string text = first == std::string::npos ? "" : creature_search_input_.substr(first, last - first + 1);
    uint64_t id = 0;
    const auto end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, id);
    if (result.ec != std::errc{} || result.ptr != end || id == 0 || (!by_guid && id > UINT32_MAX)) {
        ShowToast(settings_.lang == Lang::Hu ? "Adj meg egy érvényes, pozitív Entry ID-t vagy GUID-ot." :
            "Enter a valid positive Entry ID or GUID.", "error");
        return;
    }
    spawns_loading_ = true;
    RenderSpawns();
    RunAsyncDb([this, id, by_guid]() -> std::function<void()> {
        std::vector<ZoneSpawnRow> rows;
        std::string err;
        const bool ok = db_.FindCreatureSpawns(id, by_guid, rows, err);
        return [this, ok, err = std::move(err), rows = std::move(rows)]() mutable {
            spawns_loading_ = false;
            if (ok) {
                creature_search_active_ = true;
                creature_search_truncated_ = rows.size() > 150;
                if (creature_search_truncated_) rows.resize(150);
                creature_search_guids_.clear();
                spawn_type_filter_ = "all";
                spawn_phase_filter_.clear();
                spawn_search_filter_.clear();
                std::unordered_set<uint64_t> staged;
                for (const auto& row : zone_spawns_) {
                    if (!row.is_gameobject && !row.is_new) staged.insert(row.guid);
                }
                for (auto& row : rows) {
                    creature_search_guids_.insert(row.guid);
                    if (staged.insert(row.guid).second) zone_spawns_.push_back(std::move(row));
                }
                RenderTopbar();
            } else {
                ShowToast(err, "error");
            }
            if (active_module_ == Module::Spawns) RenderSpawns();
        };
    });
}

void PhaserController::LoadZoneSpawnsFromDb(uint32_t zone_id) {
    if (spawns_loading_) return;
    if (!connected_) { ShowToast(T("notConnected"), "error"); return; }
    std::vector<uint32_t> pids;
    for (const auto& pd : phase_defs_) {
        if (zone_id > 0 && pd.zone_id != zone_id) continue;
        std::istringstream iss(pd.phase_id);
        std::string tok;
        while (iss >> tok) {
            uint32_t p = ParseU32(tok, 0);
            if (p > 0) pids.push_back(p);
        }
    }
    spawns_loading_ = true;
    if (active_module_ == Module::Spawns) RenderSpawns();
    RunAsyncDb([this, zone_id, pids]() -> std::function<void()> {
        std::vector<ZoneSpawnRow> spawns;
        std::string err;
        bool ok = db_.LoadZoneSpawns(zone_id, pids, spawns, err);
        return [this, ok, err, spawns, zone_id]() mutable {
            spawns_loading_ = false;
            if (!ok) {
                ShowToast(err, "error");
                if (active_module_ == Module::Spawns) RenderSpawns();
                return;
            }
            // Reload the zone without dropping staged edits, including off-zone search results.
            for (auto& row : zone_spawns_) {
                if (!row.is_new && !row.dirty && !row.marked_delete) continue;
                auto match = std::find_if(spawns.begin(), spawns.end(), [&](const ZoneSpawnRow& loaded) {
                    return !row.is_new && row.guid == loaded.guid && row.is_gameobject == loaded.is_gameobject;
                });
                if (match == spawns.end()) spawns.push_back(std::move(row));
                else *match = std::move(row);
            }
            zone_spawns_ = std::move(spawns);
            creature_search_active_ = false;
            creature_search_guids_.clear();
            RenderSidebar();
            RenderTopbar();
            if (active_module_ == Module::Spawns) RenderSpawns();
            ShowToast("Loaded " + std::to_string(zone_spawns_.size()) + " NPC/Object spawns for Zone " + std::to_string(zone_id), "info");
        };
    });
}

void PhaserController::AddNewZoneSpawn(bool is_gameobject, const std::string& phase_id) {
    uint32_t z = EffectiveActiveZoneId();
    uint64_t next_guid = 90000001ULL;
    uint16_t map_guess = 0;
    uint32_t area_guess = z;
    float px = 0.0f, py = 0.0f, pz = 0.0f, po = 0.0f;
    for (const auto& s : zone_spawns_) {
        if (s.guid >= next_guid) next_guid = s.guid + 1;
        if (map_guess == 0 && s.map > 0) {
            map_guess = s.map;
            area_guess = (s.area_id > 0) ? s.area_id : z;
            px = s.pos_x;
            py = s.pos_y;
            pz = s.pos_z;
            po = s.orientation;
        }
    }
    std::string pid = phase_id;
    if (pid.empty()) pid = !spawn_phase_filter_.empty() ? spawn_phase_filter_ : (!phase_defs_.empty() && !phase_defs_[0].phase_id.empty() ? phase_defs_[0].phase_id : "169");

    ZoneSpawnRow nr;
    nr.is_gameobject = is_gameobject;
    nr.guid = next_guid;
    nr.entry = 0;
    nr.name = is_gameobject ? "New Zone GameObject" : "New Zone NPC";
    nr.map = map_guess;
    nr.zone_id = z;
    nr.area_id = area_guess;
    nr.phase_mask = 1;
    nr.phase_id = pid;
    nr.orig_phase_id = pid;
    nr.pos_x = px;
    nr.pos_y = py;
    nr.pos_z = pz;
    nr.orientation = po;
    nr.is_new = true;
    zone_spawns_.insert(zone_spawns_.begin(), std::move(nr));
    spawn_phase_filter_.clear();
    if (spawn_type_filter_ != "all" && spawn_type_filter_ != (is_gameobject ? "go" : "npc")) {
        spawn_type_filter_ = "all";
    }
    RenderAll();
}

void PhaserController::DuplicateZoneSpawn(size_t idx) {
    if (idx >= zone_spawns_.size()) return;
    ZoneSpawnRow copy = zone_spawns_[idx];
    uint64_t next_guid = 90000001ULL;
    for (const auto& s : zone_spawns_) {
        if (s.guid >= next_guid) next_guid = s.guid + 1;
    }
    copy.guid = next_guid;
    if (!copy.name.empty()) copy.name += " (copy)";
    copy.is_new = true;
    copy.dirty = false;
    copy.marked_delete = false;
    copy.orig_phase_id = copy.phase_id;
    zone_spawns_.insert(zone_spawns_.begin() + static_cast<ptrdiff_t>(idx + 1), std::move(copy));
    RenderAll();
}

void PhaserController::AddPhaseToActiveZone() {
    uint32_t z = ParseU32(zone_input_str_, active_zone_id_);
    if (z == 0 && !phase_defs_.empty()) z = phase_defs_[0].zone_id;
    if (z == 0) z = 8490;
    active_zone_id_ = z;
    zone_input_str_ = std::to_string(z);

    uint16_t next_e = 1;
    for (const auto& pd : phase_defs_) {
        if (pd.zone_id == z && pd.entry >= next_e) {
            next_e = static_cast<uint16_t>(pd.entry + 1);
        }
    }
    PhaseDefinitionRow nr{z, next_e, 0, "1001", 0, 0, 0, 0, "Zone " + std::to_string(z) + " - New Phase"};
    expanded_phase_defs_.insert((static_cast<uint64_t>(nr.zone_id) << 16) | static_cast<uint64_t>(nr.entry));
    phase_defs_.insert(phase_defs_.begin(), std::move(nr));
    phase_list_filter_.clear();
    RenderAll();
    ShowToast("Added Entry #" + std::to_string(next_e) + " to Zone " + std::to_string(z), "success");
}

void PhaserController::DuplicatePhaseDef(size_t pd_idx) {
    if (pd_idx >= phase_defs_.size()) return;
    PhaseDefinitionRow copy = phase_defs_[pd_idx];
    uint16_t old_e = copy.entry;
    uint16_t next_e = 1;
    for (const auto& pd : phase_defs_) {
        if (pd.zone_id == copy.zone_id && pd.entry >= next_e) {
            next_e = static_cast<uint16_t>(pd.entry + 1);
        }
    }
    copy.entry = next_e;
    copy.comment += " (copy)";
    expanded_phase_defs_.insert((static_cast<uint64_t>(copy.zone_id) << 16) | static_cast<uint64_t>(copy.entry));

    std::vector<PhaseConditionRow> cloned_conds;
    for (const auto& c : conditions_) {
        if (c.source_type == 23 && c.source_group == copy.zone_id && c.source_entry == static_cast<int32_t>(old_e)) {
            PhaseConditionRow cc = c;
            cc.source_entry = static_cast<int32_t>(next_e);
            cloned_conds.push_back(std::move(cc));
        }
    }
    conditions_.insert(conditions_.end(), cloned_conds.begin(), cloned_conds.end());
    phase_defs_.insert(phase_defs_.begin() + static_cast<ptrdiff_t>(pd_idx + 1), std::move(copy));
    RenderAll();
    ShowToast("Duplicated to Entry #" + std::to_string(next_e), "success");
}

void PhaserController::RunSmokeExercise() {
    ApplyPreset("preset_quest_chain_3stage", false);
    DuplicatePhaseDef(0);
    AddNewZoneSpawn(false, "1001");
    AddNewZoneSpawn(true, "1002");
    DuplicateZoneSpawn(0);
    active_module_ = Module::PhaseDefs;
    RenderAll();
    active_module_ = Module::Spawns;
    RenderAll();
    active_module_ = Module::SqlStudio;
    RenderAll();
    settings_.theme = Theme::Light;
    ApplyBodyThemeClass();
    active_modal_ = ModalType::ZoneBrowser;
    RenderAll();
}

} // namespace phaser
