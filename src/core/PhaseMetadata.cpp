#include "PhaseMetadata.h"
#include <sstream>

namespace phaser {

const std::vector<EnumOption>& GetPhasingFlags() {
    static const std::vector<EnumOption> flags = {
        {0x01, "OVERWRITE_EXISTING", "Overrides default phase 169 and earlier matched phases"},
        {0x02, "NO_MORE_PHASES", "Stops evaluating higher-entry phase_definitions in this zone"},
        {0x04, "NEGATE_PHASE", "Adds phase as excluded/invisible instead of visible"},
    };
    return flags;
}

const std::vector<EnumOption>& GetConditionTypes() {
    static const std::vector<EnumOption> conds = {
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
        {14, "QUEST_NONE", "quest_id"},
        {15, "CLASS", "class_mask"},
        {16, "RACE", "race_mask"},
        {17, "ACHIEVEMENT", "achievement_id"},
        {18, "TITLE", "title id"},
        {19, "SPAWNMASK", "spawnMask"},
        {20, "GENDER", "gender"},
        {21, "UNIT_STATE", "unitState"},
        {22, "MAPID", "map_id"},
        {23, "AREAID", "area_id"},
        {24, "CREATURE_TYPE", "cinfo.type"},
        {25, "SPELL", "spell_id"},
        {26, "PHASEID", "phaseid"},
        {27, "LEVEL", "level, ComparisonType (0=EQ,1=GT,2=LT,3=GTE,4=LTE)"},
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
        {58, "IN_RAID_OR_GROUP", "0=not in raid, isRaid, isGroup"},
        {59, "CURRENCY_ON_WEEK", "currency_id, countMin, countMax"},
        {60, "WORLD_QUEST", "QuestID"},
        {61, "HAS_POWER", "PowerType, > this, < this"},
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
        {75, "WEEKLY_QUEST_DONE", "quest"},
        {76, "REPUTATION_VALUE", "faction_id, rep_value"},
    };
    return conds;
}

const std::vector<EnumOption>& GetConditionSourceTypes() {
    static const std::vector<EnumOption> src = {
        {23, "PHASE_DEFINITION", "SourceGroup=zoneId, SourceEntry=entry, SourceId=0"},
        {35, "TERRAIN_SWAP", "SourceGroup=0, SourceEntry=TerrainSwapMap, SourceId=0"},
    };
    return src;
}

std::string GetConditionLabel(int cond_type) {
    for (const auto& o : GetConditionTypes()) {
        if (o.value == cond_type) return o.label;
    }
    return "UNKNOWN_" + std::to_string(cond_type);
}

std::string GetConditionTooltip(int cond_type) {
    for (const auto& o : GetConditionTypes()) {
        if (o.value == cond_type) return o.comment;
    }
    return "";
}

ConditionTypeMeta GetConditionMeta(int cond_type) {
    ConditionTypeMeta m;
    auto set1 = [&](const char* en, const char* hu) { m.has_value1 = true; m.value1 = {en, hu}; };
    auto set2 = [&](const char* en, const char* hu) { m.has_value2 = true; m.value2 = {en, hu}; };
    auto set3 = [&](const char* en, const char* hu) { m.has_value3 = true; m.value3 = {en, hu}; };

    switch (cond_type) {
        case 0: m.has_target = false; break;
        case 1: set1("Spell ID", "Spell ID"); set2("Effect Index", "Effekt Index"); set3("Use Target (0/1)", "Target hasznalat (0/1)"); break;
        case 2: set1("Item ID", "Targy ID"); set2("Count", "Mennyiseg"); set3("Bank (0/1)", "Bank (0/1)"); break;
        case 3: set1("Item ID", "Targy ID"); break;
        case 4: set1("Zone ID", "Zona ID"); break;
        case 5: set1("Faction ID", "Fakcio ID"); set2("Rank Mask", "Rang Maszk"); break;
        case 6: set1("Team (469=Ally, 67=Horde)", "Csapat (469=Szov, 67=Horda)"); break;
        case 7: set1("Skill ID", "Szakertelem ID"); set2("Skill Value", "Ertek"); break;
        case 8: case 9: case 14: case 28: case 60: case 67: case 68: case 75:
            set1("Quest ID", "Kuldetes ID"); break;
        case 10: set1("Drunken State", "Reszegseg"); break;
        case 11: set1("WorldState Index", "Index"); set2("Value", "Ertek"); break;
        case 12: set1("Game Event ID", "Esemeny ID"); break;
        case 13: set1("Entry", "Entry"); set2("Data", "Adat"); break;
        case 15: set1("Class Mask", "Kaszt Maszk"); break;
        case 16: set1("Race Mask", "Faj Maszk"); break;
        case 17: case 45: set1("Achievement ID", "Achievement ID"); break;
        case 18: set1("Title ID", "Cim ID"); break;
        case 19: set1("Spawn Mask", "Spawn Maszk"); break;
        case 20: set1("Gender (0=M, 1=F)", "Nem (0=F, 1=N)"); break;
        case 21: set1("Unit State", "Unit Allapot"); break;
        case 22: set1("Map ID", "Terkep ID"); break;
        case 23: set1("Area ID", "Terulet ID"); break;
        case 24: set1("Creature Type", "Creature Tipus"); break;
        case 25: set1("Spell ID", "Spell ID"); break;
        case 26: set1("Phase ID", "Fazis ID"); break;
        case 27: set1("Level", "Szint"); set2("Comparison (0-4)", "Osszehasonlitas (0-4)"); break;
        case 29: set1("Creature Entry", "Creature Entry"); set2("Distance", "Tavolsag"); break;
        case 30: set1("GameObject Entry", "GO Entry"); set2("Distance", "Tavolsag"); break;
        case 31: set1("TypeID", "TypeID"); set2("Entry", "Entry"); set3("GUID", "GUID"); break;
        case 32: set1("TypeMask", "TypeMaszk"); break;
        case 33: m.has_target = false; set1("Target (0-2)", "Target (0-2)"); set2("RelationType", "Kapcsolat"); break;
        case 34: m.has_target = false; set1("Target (0-2)", "Target (0-2)"); set2("RankMask", "Rang Maszk"); break;
        case 35: m.has_target = false; set1("Target (0-2)", "Target (0-2)"); set2("Distance", "Tavolsag"); set3("Comparison (0-4)", "Osszehasonlitas (0-4)"); break;
        case 36: case 46: case 56: case 62: case 63: case 64: case 66: case 69: case 71: case 74: break;
        case 37: set1("HP Value", "HP Ertek"); set2("Comparison (0-4)", "Osszehasonlitas (0-4)"); break;
        case 38: set1("HP %", "HP %"); set2("Comparison (0-4)", "Osszehasonlitas (0-4)"); break;
        case 39: set1("Area ID", "Terulet ID"); break;
        case 40: case 42: set1("Scene ID", "Scene ID"); break;
        case 41: set1("Quest ID", "Kuldetes ID"); set2("Objective ID", "Cel ID"); set3("Count", "Darab"); break;
        case 43: set1("Building Type", "Epulet Tipus"); set2("Level", "Szint"); break;
        case 44: set1("Scenario ID", "Scenario ID"); set2("Step ID", "Lepes ID"); break;
        case 47: set1("TerrainSwap", "TerrainSwap"); break;
        case 48: set1("StateType", "Allapot Tipus"); set2("State", "Allapot"); break;
        case 49: set1("Talent ID", "Talent ID"); break;
        case 50: case 59: set1("Currency ID", "Valuta ID"); set2("Min Count", "Min"); set3("Max Count", "Max"); break;
        case 51: case 52: set1("CriteriaTree ID", "CriteriaTree ID"); break;
        case 53: set1("ModifierTree ID", "ModifierTree ID"); break;
        case 54: set1("Item Entry", "Targy Entry"); set2("Min Level", "Min Szint"); set3("Max Level", "Max Szint"); break;
        case 55: set1("Spec ID", "Spec ID"); break;
        case 57: set1("Item Entry (0=any)", "Targy Entry"); set2("Min Power", "Min Power"); set3("Max Power", "Max Power"); break;
        case 58: set1("Invert (0/1)", "Invert (0/1)"); set2("IsRaid (0/1)", "Raid (0/1)"); set3("IsGroup (0/1)", "Group (0/1)"); break;
        case 61: set1("Power Type", "Power Tipus"); set2("Greater Than", "Nagyobb mint"); set3("Less Than", "Kisebb mint"); break;
        case 65: set1("Spell ID", "Spell ID"); set2("Stack Amount", "Stack"); break;
        case 70: set1("Pet Type Mask", "Pet Maszk"); break;
        case 72: set1("Quest ID", "Kuldetes ID"); set2("State Mask", "Allapot Maszk"); break;
        case 73: set1("Difficulty ID", "Nehezseg ID"); break;
        case 76: set1("Faction ID", "Fakcio ID"); set2("Reputation Value", "Hirnev Ertek"); break;
        default: set1("Value 1", "Ertek 1"); set2("Value 2", "Ertek 2"); set3("Value 3", "Ertek 3"); break;
    }
    return m;
}

bool IsAllowedForPhaseDefinition(int cond_type) {
    switch (cond_type) {
        case 1:  // AURA
        case 4:  // ZONEID
        case 6:  // TEAM
        case 8:  // QUESTREWARDED
        case 9:  // QUESTTAKEN
        case 12: // ACTIVE_EVENT
        case 13: // INSTANCE_INFO
        case 14: // QUEST_NONE
        case 15: // CLASS
        case 16: // RACE
        case 23: // AREAID
        case 27: // LEVEL
        case 28: // QUEST_COMPLETE
        case 39: // AREA_EXPLORED
        case 40: // SCENE_SEEN
        case 41: // QUEST_OBJECTIVE_DONE
        case 42: // SCENE_TRIGER_EVENT
        case 44: // SCENARION_STEP
        case 49: // CLASS_HALL_ADVANCEMENT
        case 55: // SPEC_ID
        case 56: // ON_TRANSPORT
            return true;
        default:
            return false;
    }
}

std::string DescribeCondition(const PhaseConditionRow& c) {
    std::ostringstream oss;
    if (c.negative) oss << "NOT ";
    oss << GetConditionLabel(c.condition_type) << "(" << c.value1;
    auto meta = GetConditionMeta(c.condition_type);
    if (meta.has_value2) oss << ", " << c.value2;
    if (meta.has_value3) oss << ", " << c.value3;
    oss << ")";
    return oss.str();
}

std::string FormatPhasingFlags(uint8_t flags) {
    if (flags == 0) return "None";
    std::string out;
    auto add = [&](const char* s) {
        if (!out.empty()) out += " | ";
        out += s;
    };
    if (flags & 0x01) add("OVERWRITE");
    if (flags & 0x02) add("NO_MORE");
    if (flags & 0x04) add("NEGATE");
    uint8_t rem = flags & ~uint8_t(0x07);
    if (rem != 0) {
        std::string extra = "BIT_" + std::to_string(rem);
        add(extra.c_str());
    }
    return out;
}

} // namespace phaser
