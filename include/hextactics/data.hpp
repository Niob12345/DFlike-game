// data.hpp — load game content from external JSON (TЗ §4.1 / §7 moddability).
//
// Everything the simulation needs — damage types, unit templates, maps and
// missions — is described in data files, so content and balance can change
// (or be modded) without recompiling the core.
#pragma once
#include "damage.hpp"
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

// Parse one unit template from a JSON object.
UnitTemplate loadUnitTemplate(const JsonValue& obj);

// Load every *.json unit file in a directory into a template table.
std::unordered_map<std::string, UnitTemplate> loadUnitDir(const std::string& dir);

// Load a map + mission from a single JSON file (see data/maps/*.json).
// Returns the grid and fills `mission` from the same document.
HexGrid loadMap(const JsonValue& root, Mission& missionOut);
HexGrid loadMapFile(const std::string& path, Mission& missionOut);

} // namespace ht
