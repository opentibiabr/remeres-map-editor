//////////////////////////////////////////////////////////////////////
// This file is part of Remere's Map Editor
//////////////////////////////////////////////////////////////////////
// Remere's Map Editor is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// Remere's Map Editor is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with this program. If not, see <http://www.gnu.org/licenses/>.
//////////////////////////////////////////////////////////////////////

#ifndef RME_OTBM_MAP_IO_H_
#define RME_OTBM_MAP_IO_H_

#include "iomap.h"
#include "duplicate_items_policy.h"
#include <functional>
#include <string>
#include <utility>
#include <vector>

enum OTBM_ItemAttribute {
	OTBM_ATTR_DESCRIPTION = 1,
	OTBM_ATTR_EXT_FILE = 2,
	OTBM_ATTR_TILE_FLAGS = 3,
	OTBM_ATTR_ACTION_ID = 4,
	OTBM_ATTR_UNIQUE_ID = 5,
	OTBM_ATTR_TEXT = 6,
	OTBM_ATTR_DESC = 7,
	OTBM_ATTR_TELE_DEST = 8,
	OTBM_ATTR_ITEM = 9,
	OTBM_ATTR_DEPOT_ID = 10,
	OTBM_ATTR_EXT_SPAWN_MONSTER_FILE = 11,
	OTBM_ATTR_RUNE_CHARGES = 12,
	OTBM_ATTR_EXT_HOUSE_FILE = 13,
	OTBM_ATTR_HOUSEDOORID = 14,
	OTBM_ATTR_COUNT = 15,
	OTBM_ATTR_DURATION = 16,
	OTBM_ATTR_DECAYING_STATE = 17,
	OTBM_ATTR_WRITTENDATE = 18,
	OTBM_ATTR_WRITTENBY = 19,
	OTBM_ATTR_SLEEPERGUID = 20,
	OTBM_ATTR_SLEEPSTART = 21,
	OTBM_ATTR_CHARGES = 22,
	OTBM_ATTR_EXT_SPAWN_NPC_FILE = 23,
	OTBM_ATTR_EXT_ZONE_FILE = 24,

	OTBM_ATTR_ATTRIBUTE_MAP = 128
};

enum OTBM_NodeTypes_t {
	OTBM_ROOTV1 = 1,
	OTBM_MAP_DATA = 2,
	OTBM_ITEM_DEF = 3,
	OTBM_TILE_AREA = 4,
	OTBM_TILE = 5,
	OTBM_ITEM = 6,
	OTBM_TILE_SQUARE = 7,
	OTBM_TILE_REF = 8,
	OTBM_SPAWNS = 9,
	OTBM_SPAWN_AREA = 10,
	OTBM_MONSTER = 11,
	OTBM_TOWNS = 12,
	OTBM_TOWN = 13,
	OTBM_HOUSETILE = 14,
	OTBM_WAYPOINTS = 15,
	OTBM_WAYPOINT = 16,
	OTBM_SPAWN_NPC_AREA = 17,
	OTBM_SPAWNS_NPC = 18,
	OTBM_TILE_ZONE = 19
};

struct OTBM_root_header {
	uint32_t version;
	uint16_t width;
	uint16_t height;
	uint32_t majorVersionItems;
	uint32_t minorVersionItems;
};

struct OTBM_TeleportDest {
	uint16_t x;
	uint16_t y;
	uint8_t z;
};

struct OTBM_Tile_area_coords {
	uint16_t x;
	uint16_t y;
	uint8_t z;
};

struct OTBM_Tile_coords {
	uint8_t x;
	uint8_t y;
};

struct OTBM_TownTemple_coords {
	uint16_t x;
	uint16_t y;
	uint8_t z;
};

struct OTBM_HouseTile_coords {
	uint8_t x;
	uint8_t y;
	uint32_t houseid;
};

struct MapVersion;
class NodeFileReadHandle;
class NodeFileWriteHandle;
class Map;
using CyclopediaExportProgressFn = std::function<bool(int32_t, const std::string &)>;

class IOMapOTBM : public IOMap {
public:
	struct StaticHouseExportReport {
		bool success = false;
		bool filtered = false;
		size_t selectedFilterCount = 0;
		size_t matchedFilterCount = 0;
		size_t mapHousesTotal = 0;
		size_t staticDataGeneratedHouses = 0;
		size_t staticDataFinalHouses = 0;
		size_t staticMapAttemptedHouses = 0;
		size_t staticMapGeneratedHouses = 0;
		size_t staticMapFinalHouses = 0;
		std::vector<std::string> failedStaticMapHouses;
		std::vector<std::string> errors;
		std::string outputBasePath;
		std::string staticDataFileName;
		std::string staticMapDataFileName;
	};

	IOMapOTBM(MapVersion ver);
	~IOMapOTBM() = default;

	static bool getVersionInfo(const FileName &identifier, MapVersion &out_ver);

	virtual bool loadMap(Map &map, const FileName &identifier);
	virtual bool saveMap(Map &map, const FileName &identifier);
	bool saveStaticData(Map &map, const FileName &dir, const std::vector<std::string> &houseNamesFilter = {});
	bool saveCyclopediaMapData(Map &map, const FileName &dir, const CyclopediaExportProgressFn &progress = CyclopediaExportProgressFn {}, int satellitePixelsPerSquare = 2);
	const StaticHouseExportReport &getLastStaticHouseExportReport() const {
		return staticHouseExportReport_;
	}
	// Repeated items the last saved map stacks on its tiles.
	const DuplicateItems::Report &getDuplicateItemReport() const {
		return duplicateItemReport_;
	}
	// Spawn, house, zone and npc files the last saveMap(Map&, const FileName&) could not write
	const std::vector<std::string> &getUnsavedAuxiliaryFiles() const {
		return unsavedAuxiliaryFiles_;
	}

private:
	StaticHouseExportReport staticHouseExportReport_;
	DuplicateItems::Report duplicateItemReport_;
	std::vector<std::string> unsavedAuxiliaryFiles_;

protected:
	static bool getVersionInfo(NodeFileReadHandle* f, MapVersion &out_ver);

	virtual bool loadMap(Map &map, NodeFileReadHandle &handle);
	bool loadSpawnsMonster(Map &map, const FileName &dir);
	bool loadSpawnsMonster(Map &map, pugi::xml_document &doc);
	bool loadHouses(Map &map, const FileName &dir);
	bool loadHouses(Map &map, pugi::xml_document &doc);
	bool loadSpawnsNpc(Map &map, const FileName &dir);
	bool loadSpawnsNpc(Map &map, pugi::xml_document &doc);
	bool loadZones(Map &map, const FileName &dir);
	bool loadZones(Map &map, pugi::xml_document &doc);
	void rememberUnloadedFile(Map &map, const FileName &filename, const pugi::xml_parse_result &result);
	bool isUnloadedFile(const Map &map, const wxString &filepath) const;
	bool keepUnloadedFile(const Map &map, const wxString &filepath);

	virtual bool saveMap(Map &map, NodeFileWriteHandle &handle);
	bool saveSpawns(Map &map, const FileName &dir);
	bool saveSpawns(Map &map, pugi::xml_document &doc);
	bool saveHouses(Map &map, const FileName &dir);
	bool saveHouses(Map &map, pugi::xml_document &doc);
	bool saveSpawnsNpc(Map &map, const FileName &dir);
	bool saveSpawnsNpc(Map &map, pugi::xml_document &doc);
	bool saveZones(Map &map, const FileName &dir);
	bool saveZones(Map &map, pugi::xml_document &doc);
	bool serializeStaticDataHouses(Map &map, std::string &buffer);
	std::string getStaticDataFilename(const Map &map) const;
	bool serializeStaticMapDataHouses(
		Map &map,
		std::string &buffer,
		size_t* attemptedHouseCount = nullptr,
		size_t* exportedHouseCount = nullptr,
		std::vector<std::string>* failedHouseNames = nullptr
	);
	std::string getStaticMapDataFilename(const Map &map) const;
	bool serializeCyclopediaMapData(Map &map, std::string &buffer, std::vector<std::pair<std::string, std::vector<uint8_t>>> &assets, const CyclopediaExportProgressFn &progress = CyclopediaExportProgressFn {}, int satellitePixelsPerSquare = 2);
	std::string getCyclopediaMapDataFilename(const Map &map) const;
};

#endif
