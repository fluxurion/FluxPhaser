#include "I18n.h"
#include <unordered_map>

namespace phaser {

namespace {

const std::unordered_map<std::string, std::string>& GetEnMap() {
    static const std::unordered_map<std::string, std::string> m = {
        {"database", "Database"},
        {"connected", "Connected"},
        {"disconnected", "Disconnected"},
        {"connect", "Connect"},
        {"cancel", "Cancel"},
        {"close", "Close"},
        {"options", "Options"},
        {"theme", "Theme"},
        {"dark", "Dark"},
        {"light", "Light"},
        {"language", "Language"},
        {"saveToDb", "Save to DB"},
        {"import", "Import .sql"},
        {"export", "Export .sql"},
        {"clear", "Clear"},
        {"copy", "Copy SQL"},
        {"copied", "SQL copied to clipboard"},

        {"loadZoneMap", "Load Zone / Map"},
        {"zoneId", "Zone ID"},
        {"mapIdOpt", "Map ID (opt.)"},
        {"loadZone", "Load Zone"},
        {"newZone", "New Zone"},
        {"zonesInDb", "Zones in DB"},
        {"recentZones", "Recent Zones"},
        {"noRecentZones", "No recent zones"},
        {"filter", "Filter..."},

        {"welcomeTitle", "HeronCore Phasing Studio"},
        {"welcomeText", "Load a Zone from the world database or import a phasing SQL update to organize phase_definitions, SourceType 23/35 conditions, terrain swaps, and spawn PhaseIds."},

        {"tabPhases", "Phases"},
        {"tabTerrain", "Terrain Swaps"},
        {"tabSpawns", "Spawns"},
        {"tabAudit", "Audit"},
        {"tabSql", "SQL Update"},

        {"addPhase", "Add Phase Definition"},
        {"autoRenumber", "Auto-Renumber Entries"},
        {"phaseIdLabel", "PhaseId(s)"},
        {"flags", "Flags"},
        {"comment", "Comment"},
        {"legacyFields", "Legacy Fields"},
        {"conditions", "Conditions"},
        {"addCondition", "Custom Condition"},
        {"questRange", "Quest Range"},
        {"phaseAreaTitle", "phase_area Rows on Area"},
        {"markDelete", "Mark DELETE"},
        {"restore", "Restore"},

        {"terrainDefaultsTitle", "terrain_swap_defaults"},
        {"terrainWorldMapTitle", "terrain_worldmap"},
        {"terrainCondsTitle", "Terrain Swap Conditions (SourceType = 35)"},
        {"addTerrainDefault", "Add Terrain Swap"},
        {"addWorldMap", "Add WorldMap Area"},

        {"spawnsFilterAll", "All"},
        {"spawnsFilterNpc", "Creatures"},
        {"spawnsFilterGo", "GameObjects"},
        {"spawnsFilterLegacy", "Legacy phaseMask > 1"},
        {"spawnsFilterUnphased", "Unphased"},
        {"selectAll", "Select All"},
        {"deselectAll", "Deselect All"},
        {"applyPhaseSelected", "Set PhaseId on Selected"},
        {"clearLegacyMasks", "Clear phaseMask > 1"},
        {"mapMaskBtn", "Map phaseMask -> PhaseId"},

        {"auditTitle", "HeronCore Phase Diagnostics"},
        {"auditClean", "No phasing issues detected!"},
        {"quickFix", "Quick Fix"},

        {"sqlTitle", "HeronCore SQL Update Script"},
        {"incPhases", "phase_definitions + Conds (23)"},
        {"incTerrain", "Terrain Swaps + Conds (35)"},
        {"incPhaseArea", "phase_area"},
        {"incSpawns", "Spawn UPDATEs"},
        {"incCleanup", "Catch-all phaseMask=1 cleanup"},

        {"dbConnection", "Database Connection"},
        {"host", "Host"},
        {"port", "Port"},
        {"user", "User"},
        {"password", "Password"},
        {"dbName", "Database"},
        {"create", "Create"},
    };
    return m;
}

const std::unordered_map<std::string, std::string>& GetHuMap() {
    static const std::unordered_map<std::string, std::string> m = {
        {"database", "Adatbazis"},
        {"connected", "Csatlakozva"},
        {"disconnected", "Nincs kapcsolat"},
        {"connect", "Csatlakozas"},
        {"cancel", "Megse"},
        {"close", "Bezaras"},
        {"options", "Beallitasok"},
        {"theme", "Tema"},
        {"dark", "Sotet"},
        {"light", "Vilagos"},
        {"language", "Nyelv"},
        {"saveToDb", "Mentes DB-be"},
        {"import", "SQL Import"},
        {"export", "SQL Export"},
        {"clear", "Torles"},
        {"copy", "SQL Masolasa"},
        {"copied", "SQL a vagolapra masolva"},

        {"loadZoneMap", "Zona / Terkep Betoltese"},
        {"zoneId", "Zona ID"},
        {"mapIdOpt", "Terkep ID (opc.)"},
        {"loadZone", "Zona betoltese"},
        {"newZone", "Uj zona"},
        {"zonesInDb", "Zonak a DB-ben"},
        {"recentZones", "Legutobbi zonak"},
        {"noRecentZones", "Nincsenek legutobbi zonak"},
        {"filter", "Szures..."},

        {"welcomeTitle", "HeronCore Phasing Studio"},
        {"welcomeText", "Tolts be egy zonat a world adatbazisbol vagy importalj egy phasing SQL fajlt a phase_definitions, SourceType 23/35 feltetelek, terrain swapok es spawn PhaseId-k rendbetetelehez."},

        {"tabPhases", "Fazisok"},
        {"tabTerrain", "Terrain Swapok"},
        {"tabSpawns", "Spawnok"},
        {"tabAudit", "Audit"},
        {"tabSql", "SQL Update"},

        {"addPhase", "Uj Phase Definition"},
        {"autoRenumber", "Entry-k ujraszamozasa"},
        {"phaseIdLabel", "PhaseId(k)"},
        {"flags", "Flagek"},
        {"comment", "Megjegyzes"},
        {"legacyFields", "Legacy mezok"},
        {"conditions", "Feltetelek"},
        {"addCondition", "Egyeni feltetel"},
        {"questRange", "Quest Tartomany"},
        {"phaseAreaTitle", "phase_area sorok ezen a teruleten"},
        {"markDelete", "DELETE jeloles"},
        {"restore", "Visszaallitas"},

        {"terrainDefaultsTitle", "terrain_swap_defaults"},
        {"terrainWorldMapTitle", "terrain_worldmap"},
        {"terrainCondsTitle", "Terrain Swap Feltetelek (SourceType = 35)"},
        {"addTerrainDefault", "Terrain Swap hozzaadasa"},
        {"addWorldMap", "WorldMap Area hozzaadasa"},

        {"spawnsFilterAll", "Mind"},
        {"spawnsFilterNpc", "Creature-ok"},
        {"spawnsFilterGo", "GameObject-ek"},
        {"spawnsFilterLegacy", "Legacy phaseMask > 1"},
        {"spawnsFilterUnphased", "Nincs fazisa"},
        {"selectAll", "Mind kijelol"},
        {"deselectAll", "Kijeloles torlese"},
        {"applyPhaseSelected", "PhaseId beallitasa kijeloltekre"},
        {"clearLegacyMasks", "phaseMask > 1 nullazasa"},
        {"mapMaskBtn", "phaseMask -> PhaseId lekepezes"},

        {"auditTitle", "HeronCore Fazis Diagnosztika"},
        {"auditClean", "Nem talalhato phasing hiba!"},
        {"quickFix", "Gyorsjavitas"},

        {"sqlTitle", "HeronCore SQL Update Szkript"},
        {"incPhases", "phase_definitions + Feltetelek (23)"},
        {"incTerrain", "Terrain Swapok + Feltetelek (35)"},
        {"incPhaseArea", "phase_area"},
        {"incSpawns", "Spawn UPDATE-ek"},
        {"incCleanup", "Catch-all phaseMask=1 takaritas"},

        {"dbConnection", "Adatbazis kapcsolat"},
        {"host", "Host"},
        {"port", "Port"},
        {"user", "Felhasznalo"},
        {"password", "Jelszo"},
        {"dbName", "Adatbazis"},
        {"create", "Letrehozas"},
    };
    return m;
}

} // namespace

const std::string& Tr(Lang lang, const std::string& key) {
    if (lang == Lang::Hu) {
        const auto& hu = GetHuMap();
        if (auto it = hu.find(key); it != hu.end()) return it->second;
    }
    const auto& en = GetEnMap();
    if (auto it = en.find(key); it != en.end()) return it->second;
    static const std::string empty;
    return empty;
}

} // namespace phaser
