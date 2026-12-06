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
#include <cstdlib>
#include <filesystem>
#include <sstream>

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
    for (auto it = pending_tasks_.begin(); it != pending_tasks_.end();) {
        if (it->wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            auto cb = it->get();
            it = pending_tasks_.erase(it);
            if (cb) cb();
        } else {
            ++it;
        }
    }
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

    html << "<div class=\"sidebar-section\">"
         << "<div class=\"section-title\">" << EscapeXml(T("database")) << "</div>"
         << "<button class=\"db-status-btn" << (connected_ ? " connected" : "") << "\" data-action=\"open-db\">"
         << "<span class=\"db-dot" << (connected_ ? " connected" : "") << "\"></span>"
         << "<span>" << EscapeXml(connected_ ? (T("connected") + " (" + settings_.db.database + ")") : T("disconnected")) << "</span>"
         << "</button>"
         << "<div class=\"field-label\" style=\"margin-top:4dp;\">Filter (Zone / Area / Phase ID)</div>"
         << "<input type=\"text\" class=\"text\" style=\"width:100%;margin-bottom:6dp;\" data-input=\"db-filter\" placeholder=\"Zone / Area / Phase ID...\" value=\""
         << EscapeXml(db_filter_) << "\" />"
         << "<button class=\"btn-primary\" style=\"width:100%;\" data-action=\"load-db\">" << EscapeXml(T("loadFromDb")) << "</button>"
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
    nav_btn(Module::Spawns, T("navSpawns"), spell_phases_.size(), "badge-purple");
    nav_btn(Module::Templates, T("navTemplates"), GetPhasePresets().size(), "badge-cyan");
    nav_btn(Module::SqlStudio, T("navSqlStudio"), 0);
    html << "</div>";

    html << "<div class=\"sidebar-footer\">"
         << "<span class=\"badge badge-cyan\">HeronCore BFA Phasing</span>"
         << "</div>";

    el->SetInnerRML(html.str());
}

PhaseWorkspaceData PhaserController::BuildWorkspaceData() const {
    PhaseWorkspaceData ws;
    ws.phase_defs = phase_defs_;
    ws.phase_areas = phase_areas_;
    ws.phase_names = phase_names_;
    ws.terrain_swaps = terrain_swaps_;
    ws.terrain_worldmaps = terrain_worldmaps_;
    ws.spell_phases = spell_phases_;
    ws.conditions = conditions_;
    ws.spawn_batches = spawn_batches_;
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

    std::ostringstream html;
    html << "<div class=\"topbar-left\">"
         << "<span class=\"badge badge-cyan\">PhaseDefs: " << phase_defs_.size() << "</span>"
         << "<span class=\"badge badge-purple\">Conds: " << conditions_.size() << "</span>"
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
             << "<div style=\"display:flex;flex-direction:row;\">"
             << "<button class=\"btn-ghost\" style=\"margin-right:6dp;\" data-action=\"open-pd-flags\" data-idx=\"" << i << "\">Flags (" << static_cast<int>(pd.flags) << ")</button>"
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

        // Matching conditions (SourceType=23, SourceGroup=zoneId, SourceEntry=entry)
        for (size_t ci = 0; ci < conditions_.size(); ++ci) {
            const auto& c = conditions_[ci];
            if (c.source_type != 23 || c.source_group != pd.zone_id || c.source_entry != static_cast<int32_t>(pd.entry)) continue;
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
            auto flbl = [&](const ConditionFieldMeta& fm, const char* fb) {
                const std::string& s = (settings_.lang == Lang::Hu) ? fm.label_hu : fm.label_en;
                return s.empty() ? std::string(fb) : s;
            };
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

        html << "<div style=\"display:flex;flex-direction:row;flex-wrap:wrap;margin-top:8dp;\">"
             << "<button class=\"btn-cyan\" style=\"margin-right:6dp;margin-bottom:4dp;\" data-action=\"add-pd-cond\" data-idx=\"" << i << "\">" << EscapeXml(T("addCondition")) << "</button>"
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

void PhaserController::RenderSpawns() {
    auto* el = doc_->GetElementById("content-body");
    if (!el) return;

    std::ostringstream html;
    html << "<div class=\"glass-card module-header\">"
         << "<div class=\"module-title-col\"><div class=\"module-title\">" << EscapeXml(T("spawnsTitle")) << "</div>"
         << "<div class=\"module-sub\">" << EscapeXml(T("spawnsSub")) << "</div></div>"
         << "<div style=\"display:flex;flex-direction:row;\">"
         << "<button class=\"btn-primary\" style=\"margin-right:6dp;\" data-action=\"add-spawnbatch\">+ Spawn Batch</button>"
         << "<button class=\"btn-cyan\" data-action=\"add-spellphase\">+ spell_phase</button>"
         << "</div></div>";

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
        HandleClick(target);
    } else if (ev.GetId() == Rml::EventId::Change) {
        HandleInputChange(target, false);
    } else if (ev.GetId() == Rml::EventId::Keydown) {
        int key = ev.GetParameter<int>("key_identifier", 0);
        if (key == Rml::Input::KI_RETURN || key == Rml::Input::KI_NUMPADENTER) {
            HandleInputChange(target, true);
        }
    }
}

void PhaserController::HandleClick(Rml::Element* target) {
    Rml::String action;
    Rml::Element* el = FindAncestorWithAttr(target, "data-action", action);
    if (!el) return;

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
        terrain_swaps_.clear();
        terrain_worldmaps_.clear();
        spell_phases_.clear();
        conditions_.clear();
        has_exec_result_ = false;
        RenderAll();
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
    if (action == "del-phasearea" && idx < phase_areas_.size()) { phase_areas_.erase(phase_areas_.begin() + static_cast<ptrdiff_t>(idx)); RenderAll(); return; }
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
            active_zone_id_ = zone_id;
            zone_input_str_ = std::to_string(zone_id);
            phase_list_filter_.clear();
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
            ShowToast("Loaded Zone " + std::to_string(zone_id) + ": " + std::to_string(phase_defs_.size()) + " phases, " + std::to_string(conds.size()) + " conditions", "success");
        };
    });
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
    active_module_ = Module::PhaseDefs;
    RenderAll();
    active_module_ = Module::SqlStudio;
    RenderAll();
    settings_.theme = Theme::Light;
    ApplyBodyThemeClass();
    active_modal_ = ModalType::ZoneBrowser;
    RenderAll();
}

} // namespace phaser
