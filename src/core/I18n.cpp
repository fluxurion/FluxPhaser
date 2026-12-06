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
        {"disconnect", "Disconnect"},
        {"cancel", "Cancel"},
        {"save", "Save"},
        {"close", "Close"},
        {"delete", "Delete"},
        {"copy", "Copy SQL"},
        {"copied", "SQL copied to clipboard"},
        {"exportSql", "Export .sql"},
        {"runSql", "Run SQL on DB"},
        {"loadFromDb", "Load from DB"},
        {"search", "Search"},
        {"filter", "Filter..."},
        {"theme", "Theme"},
        {"language", "Language"},
        {"fullscreen", "Fullscreen (F11)"},
        {"options", "Options"},
        {"host", "Host"},
        {"port", "Port"},
        {"user", "User"},
        {"password", "Password"},
        {"dbName", "Database"},
        {"dbConnection", "Database Connection"},

        {"navPhaseDefs", "Phase Definitions"},
        {"navPhaseArea", "Phase Area"},
        {"navTerrain", "Terrain & Map Swaps"},
        {"navPhaseNames", "Phase Names"},
        {"navSpawns", "Spell & Spawns"},
        {"navTemplates", "Templates"},
        {"navSqlStudio", "SQL Studio"},

        {"phaseDefsTitle", "Zone Phase Definitions (phase_definitions + conditions)"},
        {"phaseDefsSub", "HeronCore conditional zone phasing using SourceType=23 (PHASE_DEFINITION). Default phase 169 is preserved unless OVERWRITE_EXISTING (0x01) is set."},
        {"phaseAreaTitle", "Area Unconditional Phases (phase_area + disables)"},
        {"phaseAreaSub", "HeronCore phase_area entries apply unconditionally to an AreaId (unless disabled in disables sourceType=11). Use Convert to turn one into a conditional phase_definitions row."},
        {"terrainTitle", "Terrain Swaps & WorldMap Swaps"},
        {"terrainSub", "Manage terrain_swap_defaults, terrain_worldmap, and SourceType=35 (TERRAIN_SWAP) conditions."},
        {"phaseNamesTitle", "Phase Name Registry (phase_name)"},
        {"phaseNamesSub", "Human-readable labels for Phase IDs. Saved locally and optionally synced/created in MySQL."},
        {"spawnsTitle", "Spell Phase & Spawn Batch Updater"},
        {"spawnsSub", "Manage spell_phase entries and generate UPDATE statements for creature, gameobject, conversation, or eventobject spawns."},
        {"templatesTitle", "HeronCore Phasing Templates"},
        {"templatesSub", "Ready-to-use HeronCore phasing patterns with preconfigured conditions and phase names."},
        {"sqlStudioTitle", "SQL Studio & Direct Executor"},
        {"sqlStudioSub", "Inspect generated HeronCore SQL, export to file, or run directly inside a MySQL transaction."},

        {"addRow", "+ Add Row"},
        {"addCondition", "+ Add Condition"},
        {"convertToCond", "Convert -> PhaseDef"},
        {"applyPreset", "Load Preset"},
        {"appendPreset", "+ Append"},
        {"confirmRunTitle", "Execute SQL on Database"},
        {"confirmRunText", "Are you sure you want to execute the generated SQL batch directly against the connected database? Runs inside a transaction (ROLLBACK on error)."},
        {"runNow", "Execute Now"},
        {"whitelistOk", "HeronCore Whitelist OK"},
        {"whitelistWarn", "Not in PhaseDef Whitelist!"},
        {"notConnected", "Not connected to database. Connect first or export SQL."},
        {"exportUpdate", "Export Update"},
        {"exportUpdateTitle", "Export HeronCore World SQL Update"},
        {"updatesDir", "HeronCore Updates Directory"},
        {"fileSlug", "Update File Slug"},
        {"headerDesc", "SQL Header Comment"},
        {"clearPhaseAreaOpt", "Clear phase_area for these zoneIds"},
        {"includePhaseNameOpt", "Include phase_name table SQL"},
        {"writeUpdateFile", "Write Update File"},
        {"loadZone", "Load Zone"},
        {"browseZones", "Browse Zones"},
        {"zoneBrowserTitle", "Existing Zones in Database"},
        {"addPhaseToZone", "+ Add Phase to Zone"},
        {"duplicate", "Duplicate"},
        {"filterPhases", "Filter phases (ID / comment)..."},
    };
    return m;
}

const std::unordered_map<std::string, std::string>& GetHuMap() {
    static const std::unordered_map<std::string, std::string> m = {
        {"database", "Adatbázis"},
        {"connected", "Csatlakozva"},
        {"disconnected", "Nincs kapcsolat"},
        {"connect", "Csatlakozás"},
        {"disconnect", "Lecsatlakozás"},
        {"cancel", "Mégse"},
        {"save", "Mentés"},
        {"close", "Bezárás"},
        {"delete", "Törlés"},
        {"copy", "SQL másolása"},
        {"copied", "SQL vágólapra másolva"},
        {"exportSql", "Export .sql"},
        {"runSql", "Futtatás DB-n"},
        {"loadFromDb", "Betöltés DB-ből"},
        {"search", "Keresés"},
        {"filter", "Szűrés..."},
        {"theme", "Téma"},
        {"language", "Nyelv"},
        {"fullscreen", "Teljes képernyő (F11)"},
        {"options", "Beállítások"},
        {"host", "Host"},
        {"port", "Port"},
        {"user", "Felhasználó"},
        {"password", "Jelszó"},
        {"dbName", "Adatbázis"},
        {"dbConnection", "Adatbázis kapcsolat"},

        {"navPhaseDefs", "Phase Definitions"},
        {"navPhaseArea", "Phase Area"},
        {"navTerrain", "Terrain & Map Swap"},
        {"navPhaseNames", "Phase Nevek"},
        {"navSpawns", "Spell & Spawnok"},
        {"navTemplates", "Sablonok"},
        {"navSqlStudio", "SQL Stúdió"},

        {"phaseDefsTitle", "Zóna Fázis Definíciók (phase_definitions + conditions)"},
        {"phaseDefsSub", "HeronCore feltételes zóna fázisolás SourceType=23 (PHASE_DEFINITION) használatával. A 169-es alap fázis megmarad, hacsak nincs OVERWRITE_EXISTING (0x01)."},
        {"phaseAreaTitle", "Területi Alap Fázisok (phase_area + disables)"},
        {"phaseAreaSub", "A phase_area bejegyzések feltétel nélkül érvényesek az AreaId-ra (ha nincsenek tiltva a disables sourceType=11 alatt). Átalakíthatod feltételes phase_definitions sorrá."},
        {"terrainTitle", "Terrain Swap & WorldMap Swap"},
        {"terrainSub", "terrain_swap_defaults, terrain_worldmap és SourceType=35 (TERRAIN_SWAP) feltételek kezelése."},
        {"phaseNamesTitle", "Phase Név Regiszter (phase_name)"},
        {"phaseNamesSub", "Olvasható nevek a Phase ID-khoz. Helyben is mentődnek, és opcionálisan szinkronizálhatók MySQL-be."},
        {"spawnsTitle", "Spell Phase & Spawn Tömeges Frissítő"},
        {"spawnsSub", "spell_phase sorok és UPDATE lekérdezések generálása creature, gameobject, conversation vagy eventobject spawnokhoz."},
        {"templatesTitle", "HeronCore Phasing Sablonok"},
        {"templatesSub", "Előre beállított HeronCore fázisolási minták feltételekkel és phase nevekkel."},
        {"sqlStudioTitle", "SQL Stúdió & Közvetlen Futtató"},
        {"sqlStudioSub", "Generált HeronCore SQL megtekintése, exportálása vagy azonnali futtatása MySQL tranzakcióban."},

        {"addRow", "+ Új sor"},
        {"addCondition", "+ Feltétel hozzáadása"},
        {"convertToCond", "Átalakítás -> PhaseDef"},
        {"applyPreset", "Sablon betöltése"},
        {"appendPreset", "+ Hozzáfűzés"},
        {"confirmRunTitle", "SQL futtatása az adatbázison"},
        {"confirmRunText", "Biztosan lefuttatod a generált SQL lekérdezéseket a csatlakoztatott adatbázison? Tranzakcióban fut (hiba esetén ROLLBACK)."},
        {"runNow", "Futtatás most"},
        {"whitelistOk", "HeronCore Whitelist OK"},
        {"whitelistWarn", "Nincs a PhaseDef Whitelistben!"},
        {"notConnected", "Nincs adatbázis kapcsolat. Csatlakozz először vagy exportálj SQL-be."},
        {"exportUpdate", "Export Update"},
        {"exportUpdateTitle", "HeronCore World SQL Update Exportálása"},
        {"updatesDir", "HeronCore Updates Mappa"},
        {"fileSlug", "Fájlnév azonosító (slug)"},
        {"headerDesc", "SQL fejléc megjegyzés"},
        {"clearPhaseAreaOpt", "phase_area törlése ezekhez a zónákhoz"},
        {"includePhaseNameOpt", "phase_name SQL beillesztése"},
        {"writeUpdateFile", "Update Fájl Mentése"},
        {"loadZone", "Zóna betöltése"},
        {"browseZones", "Zónák böngészése"},
        {"zoneBrowserTitle", "Meglévő Zónák az Adatbázisban"},
        {"addPhaseToZone", "+ Új Phase ehhez a Zónához"},
        {"duplicate", "Másolás"},
        {"filterPhases", "Phase szűrés (ID / megjegyzés)..."},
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
