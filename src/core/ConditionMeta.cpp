#include "ConditionMeta.h"
#include <sstream>

namespace phaser {

const std::vector<ConditionOption>& GetAllConditionTypes() {
    static const std::vector<ConditionOption> conds = {
        {0, "NONE", "always true"},
        {1, "AURA", "spell_id, effindex, use target"},
        {2, "ITEM", "item_id, count, bank"},
        {3, "ITEM_EQUIPPED", "item_id"},
        {4, "ZONEID", "zone_id"},
        {5, "REPUTATION_RANK", "faction_id, rankMask"},
        {6, "TEAM", "player_team (469=Alliance, 67=Horde)"},
        {7, "SKILL", "skill_id, skill_value"},
        {8, "QUESTREWARDED", "quest_id"},
        {9, "QUESTTAKEN", "quest_id"},
        {10, "DRUNKENSTATE", "DrunkenState"},
        {11, "WORLD_STATE", "index, value"},
        {12, "ACTIVE_EVENT", "event_id"},
        {13, "INSTANCE_INFO", "entry, data"},
        {14, "QUEST_NONE", "quest_id (neg=1 means Has Status)"},
        {15, "CLASS", "classMask"},
        {16, "RACE", "raceMask"},
        {17, "ACHIEVEMENT", "achievement_id"},
        {18, "TITLE", "title id"},
        {19, "SPAWNMASK", "spawnMask"},
        {20, "GENDER", "gender (0=M, 1=F)"},
        {21, "UNIT_STATE", "unitState"},
        {22, "MAPID", "map_id"},
        {23, "AREAID", "area_id"},
        {24, "CREATURE_TYPE", "cinfo.type"},
        {25, "SPELL", "spell_id"},
        {26, "PHASEID", "phaseid"},
        {27, "LEVEL", "level, ComparisonType (0=eq,1=gt,2=lt,3=gte,4=lte)"},
        {28, "QUEST_COMPLETE", "quest_id"},
        {29, "NEAR_CREATURE", "creature entry, distance"},
        {30, "NEAR_GAMEOBJECT", "gameobject entry, distance"},
        {31, "OBJECT_ENTRY_GUID", "TypeID, entry, guid"},
        {32, "TYPE_MASK", "TypeMask"},
        {33, "RELATION_TO", "ConditionTarget, RelationType"},
        {34, "REACTION_TO", "ConditionTarget, rankMask"},
        {35, "DISTANCE_TO", "ConditionTarget, distance, ComparisonType"},
        {36, "ALIVE", ""},
        {37, "HP_VAL", "hpVal, ComparisonType"},
        {38, "HP_PCT", "hpPct, ComparisonType"},
        {39, "AREA_EXPLORED", "AreaID"},
        {40, "SCENE_SEEN", "SceneID"},
        {41, "QUEST_OBJECTIVE_DONE", "QuestID, ObjectiveID, Count"},
        {42, "SCENE_TRIGER_EVENT", "SceneID"},
        {43, "GARRRISON_BUILDING", "BuildType, Lvl"},
        {44, "SCENARION_STEP", "ScenarioID, stepID"},
        {45, "REALM_ACHIEVEMENT", "achievement_id"},
        {46, "IN_WATER", ""},
        {47, "TERRAIN_SWAP", "terrainSwap"},
        {48, "STAND_STATE", "stateType, state"},
        {49, "CLASS_HALL_ADVANCEMENT", "talentID"},
        {50, "CURRENCY", "currency_id, countMin, countMax"},
        {51, "CRITERIA", "criteriatree_id"},
        {52, "CRITERIA_TREE", "criteriatree_id"},
        {53, "MODIFIER_TREE", "modifiertree_id"},
        {54, "ARTIFACT_LEVEL", "itemEntry, minLevel, maxLevel"},
        {55, "SPEC_ID", "specId"},
        {56, "ON_TRANSPORT", ""},
        {57, "ARTIFACT_POWER", "itemEntry, minPower, maxPower"},
        {58, "IN_RAID_OR_GROUP", "invert, isRaid, isGroup"},
        {59, "CURRENCY_ON_WEEK", "currency_id, countMin, countMax"},
        {60, "WORLD_QUEST", "QuestID"},
        {61, "HAS_POWER", "PowerType, gt, lt"},
        {62, "GAMEMASTER", ""},
        {63, "HAS_EMOTE_STATE", ""},
        {64, "IN_COMBAT", ""},
        {65, "GET_AMOUNT_STACK_AURA", "spell_id, stack"},
        {66, "TIMEWALKING", ""},
        {67, "ACOUNT_QUEST", "quest_id"},
        {68, "DAILY_QUEST_DONE", "quest_id"},
        {69, "CHARMED", ""},
        {70, "PET_TYPE", "mask"},
        {71, "TAXI", ""},
        {72, "QUESTSTATE", "quest_id, state_mask"},
        {73, "DIFFICULTY_ID", "Difficulty"},
        {74, "HAS_GROUP", ""},
        {75, "WEEKLY_QUEST_DONE", "quest_id"},
        {76, "REPUTATION_VALUE", "faction_id, rep_value"},
    };
    return conds;
}

std::string GetConditionLabel(int cond_type) {
    for (const auto& o : GetAllConditionTypes()) {
        if (o.value == cond_type) return o.label;
    }
    return "#" + std::to_string(cond_type);
}

std::string GetConditionTooltip(int cond_type) {
    for (const auto& o : GetAllConditionTypes()) {
        if (o.value == cond_type) {
            return o.comment.empty() ? o.label : (o.label + ": " + o.comment);
        }
    }
    return "";
}

ConditionTypeMeta GetConditionFieldMeta(int cond_type) {
    ConditionTypeMeta m;
    auto s1 = [&](const char* en, const char* hu) { m.val1 = {true, en, hu}; };
    auto s2 = [&](const char* en, const char* hu) { m.val2 = {true, en, hu}; };
    auto s3 = [&](const char* en, const char* hu) { m.val3 = {true, en, hu}; };

    switch (cond_type) {
        case 0: break;
        case 1: s1("Spell ID", "Spell ID"); s2("Effect Index", "Effekt Index"); s3("Use Target", "Target"); break;
        case 2: s1("Item ID", "Targy ID"); s2("Count", "Darab"); s3("Bank (0/1)", "Bank (0/1)"); break;
        case 3: s1("Item ID", "Targy ID"); break;
        case 4: s1("Zone ID", "Zona ID"); break;
        case 5: s1("Faction ID", "Fakcio ID"); s2("Rank Mask", "Rang Maszk"); break;
        case 6: s1("Team (469=Ally, 67=Horde)", "Csapat (469/67)"); break;
        case 7: s1("Skill ID", "Skill ID"); s2("Value", "Ertek"); break;
        case 8: case 9: case 14: case 28: case 60: case 67: case 68: case 75:
            s1("Quest ID", "Kuldetes ID"); break;
        case 10: s1("Drunken State", "Reszegseg"); break;
        case 11: s1("WorldState Index", "Index"); s2("Value", "Ertek"); break;
        case 12: s1("Event ID", "Esemeny ID"); break;
        case 13: s1("Entry", "Entry"); s2("Data", "Adat"); break;
        case 15: s1("Class Mask", "Kaszt Maszk"); break;
        case 16: s1("Race Mask", "Faj Maszk"); break;
        case 17: case 45: s1("Achievement ID", "Achievement ID"); break;
        case 18: s1("Title ID", "Cim ID"); break;
        case 19: s1("Spawn Mask", "Spawn Maszk"); break;
        case 20: s1("Gender (0=M, 1=F)", "Nem (0/1)"); break;
        case 21: s1("Unit State", "Unit State"); break;
        case 22: s1("Map ID", "Terkep ID"); break;
        case 23: s1("Area ID", "Terulet ID"); break;
        case 24: s1("Creature Type", "Creature Tipus"); break;
        case 25: s1("Spell ID", "Spell ID"); break;
        case 26: s1("Phase ID", "Fazis ID"); break;
        case 27: s1("Level", "Szint"); s2("Comparison (0=eq,1=gt,2=lt,3=gte,4=lte)", "Osszehasonlitas (0-4)"); break;
        case 29: s1("Creature Entry", "Creature Entry"); s2("Distance", "Tavolsag"); break;
        case 30: s1("GO Entry", "GO Entry"); s2("Distance", "Tavolsag"); break;
        case 31: s1("TypeID", "TypeID"); s2("Entry", "Entry"); s3("GUID", "GUID"); break;
        case 32: s1("TypeMask", "TypeMaszk"); break;
        case 33: s1("Target (0-2)", "Target (0-2)"); s2("RelationType", "Kapcsolat"); break;
        case 34: s1("Target (0-2)", "Target (0-2)"); s2("RankMask", "Rang Maszk"); break;
        case 35: s1("Target (0-2)", "Target (0-2)"); s2("Distance", "Tavolsag"); s3("Comparison (0-4)", "Osszehasonlitas"); break;
        case 36: case 46: case 56: case 62: case 63: case 64: case 66: case 69: case 71: case 74: break;
        case 37: s1("HP Value", "HP Ertek"); s2("Comparison (0-4)", "Osszehasonlitas"); break;
        case 38: s1("HP %", "HP %"); s2("Comparison (0-4)", "Osszehasonlitas"); break;
        case 39: s1("Area ID", "Terulet ID"); break;
        case 40: case 42: s1("Scene ID", "Scene ID"); break;
        case 41: s1("Quest ID", "Kuldetes ID"); s2("Objective ID", "Cel ID"); s3("Count", "Darab"); break;
        case 43: s1("Building Type", "Epulet"); s2("Level", "Szint"); break;
        case 44: s1("Scenario ID", "Scenario ID"); s2("Step ID", "Lepes ID"); break;
        case 47: s1("TerrainSwap Map", "TerrainSwap"); break;
        case 48: s1("StateType", "Tipus"); s2("State", "Allapot"); break;
        case 49: s1("Talent ID", "Talent ID"); break;
        case 50: case 59: s1("Currency ID", "Valuta ID"); s2("Min", "Min"); s3("Max", "Max"); break;
        case 51: case 52: s1("CriteriaTree ID", "CriteriaTree ID"); break;
        case 53: s1("ModifierTree ID", "ModifierTree ID"); break;
        case 54: s1("Item Entry", "Targy Entry"); s2("Min Lvl", "Min"); s3("Max Lvl", "Max"); break;
        case 55: s1("Spec ID", "Spec ID"); break;
        case 57: s1("Item Entry", "Targy Entry"); s2("Min Power", "Min"); s3("Max Power", "Max"); break;
        case 58: s1("Invert", "Invert"); s2("IsRaid", "Raid"); s3("IsGroup", "Group"); break;
        case 61: s1("PowerType", "PowerType"); s2("Greater Than", "Nagyobb"); s3("Less Than", "Kisebb"); break;
        case 65: s1("Spell ID", "Spell ID"); s2("Stack", "Stack"); break;
        case 70: s1("Pet Mask", "Pet Maszk"); break;
        case 72: s1("Quest ID", "Kuldetes ID"); s2("State Mask", "Allapot Maszk"); break;
        case 73: s1("Difficulty ID", "Nehezseg ID"); break;
        case 76: s1("Faction ID", "Fakcio ID"); s2("Rep Value", "Hirnev"); break;
        default: s1("Value 1", "Ertek 1"); s2("Value 2", "Ertek 2"); s3("Value 3", "Ertek 3"); break;
    }
    return m;
}

std::string DescribeCondition(const ConditionRow& c) {
    auto cmp_str = [](uint32_t cmp) -> const char* {
        switch (cmp) {
            case 0: return "==";
            case 1: return ">";
            case 2: return "<";
            case 3: return ">=";
            case 4: return "<=";
            default: return "?";
        }
    };

    std::ostringstream oss;
    switch (c.condition_type) {
        case 1:
            oss << (c.negative ? "No Aura " : "Has Aura ") << c.val1;
            break;
        case 6:
            oss << (c.negative ? "NOT " : "") << "Team "
                << (c.val1 == 469 ? "Alliance" : (c.val1 == 67 ? "Horde" : std::to_string(c.val1)));
            break;
        case 8:
            oss << "Quest " << c.val1 << (c.negative ? " Not Rewarded" : " Rewarded");
            break;
        case 9:
            oss << "Quest " << c.val1 << (c.negative ? " Not Active" : " Taken/Active");
            break;
        case 14:
            oss << "Quest " << c.val1 << (c.negative ? " Has Status" : " No Status");
            break;
        case 26:
            oss << (c.negative ? "NOT " : "") << "In Phase " << c.val1;
            break;
        case 27:
            oss << (c.negative ? "NOT " : "") << "Level " << cmp_str(c.val2) << " " << c.val1;
            break;
        case 28:
            oss << "Quest " << c.val1 << (c.negative ? " Not Complete" : " Complete");
            break;
        case 47:
            oss << (c.negative ? "NOT " : "") << "TerrainSwap " << c.val1;
            break;
        default:
            oss << (c.negative ? "NOT " : "") << GetConditionLabel(c.condition_type)
                << " (" << c.val1 << ", " << c.val2 << ", " << c.val3 << ")";
            break;
    }
    return oss.str();
}

ConditionRow MakeQuestNoStatus(int32_t st, uint32_t sg, int32_t se, uint32_t eg, uint32_t q) {
    ConditionRow c;
    c.source_type = st; c.source_group = sg; c.source_entry = se; c.else_group = eg;
    c.condition_type = 14; c.val1 = q; c.negative = false;
    c.comment = "Quest " + std::to_string(q) + " No Status";
    return c;
}

ConditionRow MakeQuestHasStatus(int32_t st, uint32_t sg, int32_t se, uint32_t eg, uint32_t q) {
    ConditionRow c;
    c.source_type = st; c.source_group = sg; c.source_entry = se; c.else_group = eg;
    c.condition_type = 14; c.val1 = q; c.negative = true;
    c.comment = "Quest " + std::to_string(q) + " Has Status";
    return c;
}

ConditionRow MakeQuestTaken(int32_t st, uint32_t sg, int32_t se, uint32_t eg, uint32_t q) {
    ConditionRow c;
    c.source_type = st; c.source_group = sg; c.source_entry = se; c.else_group = eg;
    c.condition_type = 9; c.val1 = q; c.negative = false;
    c.comment = "Quest " + std::to_string(q) + " Taken";
    return c;
}

ConditionRow MakeQuestRewarded(int32_t st, uint32_t sg, int32_t se, uint32_t eg, uint32_t q) {
    ConditionRow c;
    c.source_type = st; c.source_group = sg; c.source_entry = se; c.else_group = eg;
    c.condition_type = 8; c.val1 = q; c.negative = false;
    c.comment = "Quest " + std::to_string(q) + " Rewarded";
    return c;
}

ConditionRow MakeQuestNotRewarded(int32_t st, uint32_t sg, int32_t se, uint32_t eg, uint32_t q) {
    ConditionRow c;
    c.source_type = st; c.source_group = sg; c.source_entry = se; c.else_group = eg;
    c.condition_type = 8; c.val1 = q; c.negative = true;
    c.comment = "Quest " + std::to_string(q) + " Not Rewarded";
    return c;
}

std::vector<ConditionRow> MakeQuestRange(
    int32_t st, uint32_t sg, int32_t se, uint32_t eg,
    uint32_t start_quest_id, uint32_t end_quest_id, bool start_must_be_rewarded) {
    std::vector<ConditionRow> out;
    if (start_quest_id > 0) {
        out.push_back(start_must_be_rewarded
            ? MakeQuestRewarded(st, sg, se, eg, start_quest_id)
            : MakeQuestHasStatus(st, sg, se, eg, start_quest_id));
    }
    if (end_quest_id > 0) {
        out.push_back(MakeQuestNotRewarded(st, sg, se, eg, end_quest_id));
    }
    return out;
}

ConditionRow MakeAuraGate(int32_t st, uint32_t sg, int32_t se, uint32_t eg, uint32_t spell_id, bool negative) {
    ConditionRow c;
    c.source_type = st; c.source_group = sg; c.source_entry = se; c.else_group = eg;
    c.condition_type = 1; c.val1 = spell_id; c.negative = negative;
    c.comment = std::string(negative ? "No Aura " : "Has Aura ") + std::to_string(spell_id);
    return c;
}

ConditionRow MakeLevelMin(int32_t st, uint32_t sg, int32_t se, uint32_t eg, uint32_t level) {
    ConditionRow c;
    c.source_type = st; c.source_group = sg; c.source_entry = se; c.else_group = eg;
    c.condition_type = 27; c.val1 = level; c.val2 = 3; c.negative = false;
    c.comment = "Level >= " + std::to_string(level);
    return c;
}

} // namespace phaser
