#include "PhasePresets.h"

namespace phaser {

const std::vector<PhasePreset>& GetPhasePresets() {
    static const std::vector<PhasePreset> presets = []() {
        std::vector<PhasePreset> v;

        // 1. Quest Chain 3-Stage Zone Phase
        {
            PhasePreset p;
            p.id = "preset_quest_chain_3stage";
            p.name_en = "Quest Chain 3-Stage Zone Phase";
            p.name_hu = "3-lepeses kuldetes zona fazis";
            p.desc_en = "Pre-quest (QUEST_NONE), active quest (QUESTTAKEN), and completed (QUESTREWARDED) phase definitions with SourceType=23 conditions.";
            p.desc_hu = "Kuldetes elotti (QUEST_NONE), aktiv (QUESTTAKEN) es leadott (QUESTREWARDED) zona fazisok SourceType=23 feltetelekkel.";
            p.category = "Quest Phasing";

            p.phase_defs = {
                {8490, 1, 0, "1001", 0, 0, 0, 0, "Stage 1 - Before Quest 50001"},
                {8490, 2, 0, "1002", 0, 0, 0, 0, "Stage 2 - While on Quest 50001"},
                {8490, 3, 0, "1003", 0, 0, 0, 0, "Stage 3 - After Quest 50001 Rewarded"},
            };
            p.phase_names = {
                {1001, "Zone Stage 1 (Pre-Quest)"},
                {1002, "Zone Stage 2 (Quest Active)"},
                {1003, "Zone Stage 3 (Post-Quest)"},
            };
            p.conditions = {
                {23, 8490, 1, 0, 0, 14, 0, 50001, 0, 0, false, 0, "", "Stage 1: Quest 50001 not taken"},
                {23, 8490, 1, 0, 0, 8,  0, 50001, 0, 0, true,  0, "", "Stage 1: Quest 50001 not rewarded"},
                {23, 8490, 2, 0, 0, 9,  0, 50001, 0, 0, false, 0, "", "Stage 2: Quest 50001 active"},
                {23, 8490, 3, 0, 0, 8,  0, 50001, 0, 0, false, 0, "", "Stage 3: Quest 50001 rewarded"},
            };
            v.push_back(std::move(p));
        }

        // 2. Aura-Gated Personal Phase
        {
            PhasePreset p;
            p.id = "preset_aura_phase";
            p.name_en = "Aura-Gated Zone Phase";
            p.name_hu = "Aura-alapu szemelyes fazis";
            p.desc_en = "Activates a phase + optional overwrite flag when the player has a specific spell aura (CONDITION_AURA=1).";
            p.desc_hu = "Akkor kapcsolja be a fazist, ha a jatekoson rajta van egy adott spell aura (CONDITION_AURA=1).";
            p.category = "Aura & Buff";
            p.phase_defs = {
                {8490, 10, 0, "2407", 0, 0, 0, 0x01, "Spirit Vision Aura Phase (Overwrite Default)"},
            };
            p.phase_names = {
                {2407, "Spirit Vision Phase"},
            };
            p.conditions = {
                {23, 8490, 10, 0, 0, 1, 0, 250000, 0, 0, false, 0, "", "Player has Spirit Vision Aura"},
            };
            v.push_back(std::move(p));
        }

        // 3. Zone Terrain Swap + WorldMap Swap
        {
            PhasePreset p;
            p.id = "preset_terrain_swap";
            p.name_en = "Zone Terrain Swap + WorldMap";
            p.name_hu = "Zona Terrain Swap + WorldMap";
            p.desc_en = "Configures terrain_swap_defaults + terrain_worldmap gated by SourceType=35 (CONDITION_SOURCE_TYPE_TERRAIN_SWAP).";
            p.desc_hu = "terrain_swap_defaults + terrain_worldmap beallitas SourceType=35 feltetellel.";
            p.category = "Terrain Swap";
            p.terrain_swaps = {
                {1643, 1945, "Kul Tiras - Post-Assault Terrain Swap"},
            };
            p.terrain_worldmaps = {
                {1945, 1161, "Boralus WorldMap Swap"},
            };
            p.conditions = {
                {35, 0, 1945, 0, 0, 8, 0, 52000, 0, 0, false, 0, "", "Enable TerrainSwap 1945 after Quest 52000"},
            };
            v.push_back(std::move(p));
        }

        // 4. Area Default Phase (phase_area)
        {
            PhasePreset p;
            p.id = "preset_area_default";
            p.name_en = "Area Unconditional Phase (phase_area)";
            p.name_hu = "Terulet alapertelmezett fazis (phase_area)";
            p.desc_en = "Assigns an unconditional phase to an AreaId in phase_area (plus phase_name entry).";
            p.desc_hu = "Feltetel nelkuli fazis hozzarendelese egy AreaId-hoz a phase_area tablaban.";
            p.category = "Area Phase";
            p.phase_areas = {
                {8717, 169, "Area default unphased visibility (169)", false},
                {8717, 7183, "Area custom phase 7183", false},
            };
            p.phase_names = {
                {169, "Default Unphased (169)"},
                {7183, "Custom Area Phase 7183"},
            };
            v.push_back(std::move(p));
        }

        // 5. Scenario Step Phase
        {
            PhasePreset p;
            p.id = "preset_scenario_step";
            p.name_en = "Scenario Step Phase";
            p.name_hu = "Scenario lepeshez kotott fazis";
            p.desc_en = "Switches zone phase dynamically per scenario step using CONDITION_SCENARION_STEP (44).";
            p.desc_hu = "Scenario lepesehez igazodo fazisvaltas CONDITION_SCENARION_STEP (44) hasznalataval.";
            p.category = "Scenario";
            p.phase_defs = {
                {9000, 1, 0, "8501", 0, 0, 0, 0x01, "Scenario Step 1 Phase"},
                {9000, 2, 0, "8502", 0, 0, 0, 0x01, "Scenario Step 2 Phase"},
            };
            p.phase_names = {
                {8501, "Scenario Step 1"},
                {8502, "Scenario Step 2"},
            };
            p.conditions = {
                {23, 9000, 1, 0, 0, 44, 0, 1400, 1, 0, false, 0, "", "Scenario 1400 Step 1"},
                {23, 9000, 2, 0, 0, 44, 0, 1400, 2, 0, false, 0, "", "Scenario 1400 Step 2"},
            };
            v.push_back(std::move(p));
        }

        return v;
    }();
    return presets;
}

} // namespace phaser
