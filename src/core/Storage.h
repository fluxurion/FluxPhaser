#pragma once

#include "PhaseTypes.h"
#include <string>
#include <vector>

namespace phaser {

class Storage {
public:
    explicit Storage(std::string app_data_dir);

    AppSettings LoadSettings() const;
    void SaveSettings(const AppSettings& s) const;

    std::vector<PhaseNameRow> LoadPhaseNames() const;
    void SavePhaseNames(const std::vector<PhaseNameRow>& names) const;

private:
    std::string dir_;
    std::string ConfigPath() const;
    std::string PhaseNamesPath() const;
};

} // namespace phaser
