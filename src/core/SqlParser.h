#pragma once

#include "PhaseTypes.h"
#include <string>

namespace phaser {

ZoneWorkspace ParsePhasingSql(const std::string& sql);

} // namespace phaser
