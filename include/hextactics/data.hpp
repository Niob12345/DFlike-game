// data.hpp — load game content from external JSON (TЗ §4.1 / §7 moddability).
//
// Everything the simulation needs — damage types, unit templates, maps and
// missions — is described in data files, so content and balance can change
// (or be modded) without recompiling the core.
#pragma once
#include "damage.hpp"
#include "effects.hpp"
#include "skill.hpp"
#include "unit.hpp"
#include "grid.hpp"
#include "battle.hpp"
#include "json.hpp"
#include <string>
#include <unordered_map>

namespace ht {

// Parse a damage-type catalogue from JSON (see data/damage_types.json).
DamageCatalog loadDamageCatalog(const JsonValue& root);
DamageCatalog loadDamageCatalogFile(const std::string& path);

// Parse a status-effect catalogue from JSON (see data/effects.json). Falls back
// to the built-in defaults when the file omits the list.
StatusCatalog loadStatusCatalog(const JsonValue& root);
StatusCatalog loadStatusCatalogFile(const std::string& path);

// Parse a skill catalogue from JSON (see data/skills.json). Falls back to the
// built-in defaults when the file omits the list.
SkillCatalog loadSkillCatalog(const JsonValue& root);
SkillCatalog loadSkillCatalogFile(const std::string& path);

// Parse the hex-element engine catalogue (see data/hex_elements.json). Falls
// back to the built-in defaults when the file is absent or empty.
HexFXCatalog loadHexFXCatalog(const JsonValue& root);
HexFXCatalog loadHexFXCatalogFile(const std::string& path);

// Parse the passive catalogue (see data/passives.json). Falls back to defaults.
PassiveCatalog loadPassiveCatalog(const JsonValue& root);

// Load the full content bundle from a data directory (damage/effects/skills/
// hexfx). Missing files fall back to built-in defaults.
Content loadContent(const std::string& dataDir);

// --- Progression save (TЗ §3 base/trust groundwork) -------------------------
// A profile of persistent unit levels: template id → level. Round-trips through
// a small JSON file ({ "units": { "guardian": 4, ... } }).
using Progress = std::unordered_map<std::string, int>;
Progress loadProgress(const JsonValue& root);
Progress loadProgressFile(const std::string& path);   // empty if the file is absent
bool saveProgressFile(const std::string& path, const Progress& p);

// Parse one unit template from a JSON object.
UnitTemplate loadUnitTemplate(const JsonValue& obj);

// Load every *.json unit file in a directory into a template table.
std::unordered_map<std::string, UnitTemplate> loadUnitDir(const std::string& dir);

// Armour-class matchup table: class id → per-damage-type resist.
using ArmorClassTable = std::unordered_map<std::string, std::unordered_map<std::string, double>>;
ArmorClassTable loadArmorClasses(const JsonValue& root);

// Load units from <dataDir>/units and merge <dataDir>/armor_classes.json matchups
// into each template's resist (the unit's own resist entries take precedence).
std::unordered_map<std::string, UnitTemplate> loadUnits(const std::string& dataDir);

// Load a map + mission from a single JSON file (see data/maps/*.json).
// Returns the grid and fills `mission` from the same document.
HexGrid loadMap(const JsonValue& root, Mission& missionOut);
HexGrid loadMapFile(const std::string& path, Mission& missionOut);

} // namespace ht
