#include "Storage.h"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>

namespace phaser {

namespace {

using json = nlohmann::json;

json ReadJson(const std::string& path) {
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

void WriteJson(const std::string& dir, const std::string& path, const json& j) {
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (ofs.is_open()) ofs << j.dump(2);
}

} // namespace

Storage::Storage(std::string app_data_dir, std::string fluxsai_config_path)
    : dir_(std::move(app_data_dir)), fluxsai_cfg_(std::move(fluxsai_config_path)) {}

std::string Storage::ConfigPath() const {
    return (std::filesystem::path(dir_) / "config.json").string();
}

std::string Storage::RecentPath() const {
    return (std::filesystem::path(dir_) / "recent.json").string();
}

AppSettings Storage::LoadSettings() const {
    AppSettings s;
    std::string path = ConfigPath();
    bool exists = std::filesystem::exists(path);
    json j = exists ? ReadJson(path) : ReadJson(fluxsai_cfg_);
    if (!j.is_object()) return s;

    s.lang = (j.value("lang", std::string("en")) == "hu") ? Lang::Hu : Lang::En;
    s.theme = (j.value("theme", std::string("dark")) == "light") ? Theme::Light : Theme::Dark;
    s.has_saved_db = j.value("has_saved_db", false);
    if (j.contains("db") && j["db"].is_object()) {
        const auto& db = j["db"];
        s.db.host = db.value("host", std::string("127.0.0.1"));
        s.db.port = db.value("port", uint16_t{3306});
        s.db.user = db.value("user", std::string("trinity"));
        s.db.password = db.value("password", std::string("trinity"));
        s.db.database = db.value("database", std::string("world"));
    }
    return s;
}

void Storage::SaveSettings(const AppSettings& s) const {
    json j = {
        {"lang", s.lang == Lang::Hu ? "hu" : "en"},
        {"theme", s.theme == Theme::Light ? "light" : "dark"},
        {"has_saved_db", s.has_saved_db},
        {"db", {
            {"host", s.db.host},
            {"port", s.db.port},
            {"user", s.db.user},
            {"password", s.db.password},
            {"database", s.db.database},
        }},
    };
    WriteJson(dir_, ConfigPath(), j);
}

std::vector<RecentZone> Storage::LoadRecentZones() const {
    std::vector<RecentZone> out;
    json j = ReadJson(RecentPath());
    if (!j.is_object() || !j.contains("recent") || !j["recent"].is_array()) return out;
    for (const auto& item : j["recent"]) {
        RecentZone rz;
        rz.zone_id = item.value("zone_id", uint32_t{0});
        rz.map_id = item.value("map_id", uint32_t{0});
        rz.phase_count = item.value("phase_count", size_t{0});
        rz.cond_count = item.value("cond_count", size_t{0});
        rz.summary = item.value("summary", std::string{});
        rz.timestamp = item.value("timestamp", int64_t{0});
        out.push_back(std::move(rz));
    }
    return out;
}

void Storage::SaveRecentZone(const ZoneWorkspace& ws) {
    if (ws.zone_id == 0) return;
    json j = ReadJson(RecentPath());
    if (!j.is_object()) j = json::object();

    json arr = json::array();
    int64_t now = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    std::string summary = ws.phase_defs.empty() ? "" : ws.phase_defs[0].comment;
    arr.push_back(json{
        {"zone_id", ws.zone_id},
        {"map_id", ws.map_id},
        {"phase_count", ws.phase_defs.size()},
        {"cond_count", ws.phase_conds.size()},
        {"summary", summary},
        {"timestamp", now},
    });
    if (j.contains("recent") && j["recent"].is_array()) {
        for (const auto& item : j["recent"]) {
            if (arr.size() >= 10) break;
            if (item.value("zone_id", uint32_t{0}) == ws.zone_id) continue;
            arr.push_back(item);
        }
    }
    j["recent"] = std::move(arr);
    WriteJson(dir_, RecentPath(), j);
}

void Storage::RemoveRecentZone(uint32_t zone_id) {
    json j = ReadJson(RecentPath());
    if (!j.contains("recent") || !j["recent"].is_array()) return;
    json arr = json::array();
    for (const auto& item : j["recent"]) {
        if (item.value("zone_id", uint32_t{0}) == zone_id) continue;
        arr.push_back(item);
    }
    j["recent"] = std::move(arr);
    WriteJson(dir_, RecentPath(), j);
}

} // namespace phaser
