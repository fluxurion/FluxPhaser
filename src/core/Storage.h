#pragma once

#include "PhaseTypes.h"
#include <string>
#include <vector>

namespace phaser {

class Storage {
public:
    Storage(std::string app_data_dir, std::string fluxsai_config_path);

    AppSettings LoadSettings() const;
    void SaveSettings(const AppSettings& settings) const;

    std::vector<RecentZone> LoadRecentZones() const;
    void SaveRecentZone(const ZoneWorkspace& ws);
    void RemoveRecentZone(uint32_t zone_id);

private:
    std::string dir_;
    std::string fluxsai_cfg_;
    std::string ConfigPath() const;
    std::string RecentPath() const;
};

} // namespace phaser
