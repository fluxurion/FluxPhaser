#pragma once

#include "PhaseTypes.h"
#include <string>

namespace phaser {

std::string EscapeSql(const std::string& s);
std::string EscapeXml(const std::string& s);

std::string GenerateWorkspaceSql(const ZoneWorkspace& ws, bool include_header = true);
std::string HighlightSqlToRml(const std::string& sql);

} // namespace phaser
