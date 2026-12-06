#pragma once

#include "PhaseTypes.h"
#include <string>
#include <vector>

namespace phaser {

constexpr uint32_t DEFAULT_PHASE = 169;

const std::vector<EnumOption>& GetPhasingFlags();
const std::vector<EnumOption>& GetConditionTypes();
const std::vector<EnumOption>& GetConditionSourceTypes();

std::string GetConditionLabel(int cond_type);
std::string GetConditionTooltip(int cond_type);
ConditionTypeMeta GetConditionMeta(int cond_type);

// Matches HeronCore ConditionMgr.cpp:1778 IsConditionTypeAllowedForPhaseDefinition
bool IsAllowedForPhaseDefinition(int cond_type);

std::string DescribeCondition(const PhaseConditionRow& c);
std::string FormatPhasingFlags(uint8_t flags);

} // namespace phaser
