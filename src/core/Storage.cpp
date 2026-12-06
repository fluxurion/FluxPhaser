#include "Storage.h"
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>

namespace phaser {

namespace {

using json = nlohmann::json;

json ReadJsonFile(const std::string& path) {
    std::ifstream ifs(path);
    if (!ifs.is_open()) return json::object();
    try {
        json j;
        ifs >> j;
        return j;
    } catch (...) {
        return json::object();
    }
}

void WriteJsonFile(const std::string& dir, const std::string& path, const json& j) {
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (ofs.is_open()) ofs << j.dump(2);
}

} // namespace

Storage::Storage(std::string app_data_dir) : dir_(std::move(app_data_dir)) {}

std::string Storage::ConfigPath() const {
    return (std::filesystem::path(dir_) / "config.json").string();
}

std::string Storage::PhaseNamesPath() const {
    return (std::filesystem::path(dir_) / "phase_names.json").string();
}

AppSettings Storage::LoadSettings() const {
    AppSettings s;
    json j = ReadJsonFile(ConfigPath());
    if (!j.is_object()) return s;
    s.lang = (j.value("lang", std::string("en")) == "hu") ? Lang::Hu : Lang::En;
    s.theme = (j.value("theme", std::string("dark")) == "light") ? Theme::Light : Theme::Dark;
    s.has_saved_db = j.value("has_saved_db", false);
    s.create_phase_name_table = j.value("create_phase_name_table", true);
    s.heroncore_updates_dir = j.value("heroncore_updates_dir", std::string("E:/heroncore/sql/updates/world"));
    if (j.contains("db") && j["db"].is_object()) {
        const auto& db = j["db"];
        s.db.host = db.value("host", std::string("127.0.0.1"));
        s.db.port = db.value("port", uint16_t{3306});
        s.db.user = db.value("user", std::string("trinity"));
        s.db.password = db.value("password", std::string("trinity"));
        s.db.database = db.value("database", std::string("bfa_world"));
    }
    return s;
}

void Storage::SaveSettings(const AppSettings& s) const {
    json j = {
        {"lang", s.lang == Lang::Hu ? "hu" : "en"},
        {"theme", s.theme == Theme::Light ? "light" : "dark"},
        {"has_saved_db", s.has_saved_db},
        {"create_phase_name_table", s.create_phase_name_table},
        {"heroncore_updates_dir", s.heroncore_updates_dir},
        {"db", {
            {"host", s.db.host},
            {"port", s.db.port},
            {"user", s.db.user},
            {"password", s.db.password},
            {"database", s.db.database},
        }},
    };
    WriteJsonFile(dir_, ConfigPath(), j);
}

std::vector<PhaseNameRow> Storage::LoadPhaseNames() const {
    std::vector<PhaseNameRow> out;
    json j = ReadJsonFile(PhaseNamesPath());
    if (!j.is_object() || !j.contains("names") || !j["names"].is_array()) {
        out.push_back({169, "Default Unphased (DEFAULT_PHASE)"});
        return out;
    }
    for (const auto& item : j["names"]) {
        PhaseNameRow r;
        r.id = item.value("id", uint32_t{0});
        r.name = item.value("name", std::string{});
        if (r.id > 0) out.push_back(std::move(r));
    }
    return out;
}

void Storage::SavePhaseNames(const std::vector<PhaseNameRow>& names) const {
    json arr = json::array();
    for (const auto& n : names) {
        arr.push_back(json{{"id", n.id}, {"name", n.name}});
    }
    WriteJsonFile(dir_, PhaseNamesPath(), json{{"names", arr}});
}

} // namespace phaser
