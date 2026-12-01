#pragma once

#include "PhaseTypes.h"
#include <string>
#include <vector>

namespace phaser {

struct ConditionOption {
    int value = 0;
    std::string label;
    std::string comment;
};

struct ConditionFieldMeta {
    bool used = false;
    std::string label_en;
    std::string label_hu;
};

struct ConditionTypeMeta {
    ConditionFieldMeta val1;
    ConditionFieldMeta val2;
    ConditionFieldMeta val3;
};

const std::vector<ConditionOption>& GetAllConditionTypes();
std::string GetConditionLabel(int cond_type);
std::string GetConditionTooltip(int cond_type);
ConditionTypeMeta GetConditionFieldMeta(int cond_type);
std::string DescribeCondition(const ConditionRow& c);

// Quick Quest-Gate Presets
ConditionRow MakeQuestNoStatus(int32_t source_type, uint32_t source_group, int32_t source_entry, uint32_t else_group, uint32_t quest_id);
ConditionRow MakeQuestHasStatus(int32_t source_type, uint32_t source_group, int32_t source_entry, uint32_t else_group, uint32_t quest_id);
ConditionRow MakeQuestTaken(int32_t source_type, uint32_t source_group, int32_t source_entry, uint32_t else_group, uint32_t quest_id);
ConditionRow MakeQuestRewarded(int32_t source_type, uint32_t source_group, int32_t source_entry, uint32_t else_group, uint32_t quest_id);
ConditionRow MakeQuestNotRewarded(int32_t source_type, uint32_t source_group, int32_t source_entry, uint32_t else_group, uint32_t quest_id);
std::vector<ConditionRow> MakeQuestRange(
    int32_t source_type,
    uint32_t source_group,
    int32_t source_entry,
    uint32_t else_group,
    uint32_t start_quest_id,
    uint32_t end_quest_id,
    bool start_must_be_rewarded);
ConditionRow MakeAuraGate(int32_t source_type, uint32_t source_group, int32_t source_entry, uint32_t else_group, uint32_t spell_id, bool negative);
ConditionRow MakeLevelMin(int32_t source_type, uint32_t source_group, int32_t source_entry, uint32_t else_group, uint32_t level);

} // namespace phaser
