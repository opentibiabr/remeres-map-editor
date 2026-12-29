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

#ifndef RME_LUA_API_H
#define RME_LUA_API_H

#include <sol/sol.hpp>
#include <cstdint>

// Forward declarations
class Tile;

// Forward declarations for API modules
namespace LuaAPI {
	// Register all APIs with the Lua state
	void registerAll(sol::state &lua);

	// Individual API registration functions
	void registerApp(sol::state &lua);
	void registerDialog(sol::state &lua);

	void registerPosition(sol::state &lua);
	void registerItem(sol::state &lua);
	void registerTile(sol::state &lua);
	void registerMap(sol::state &lua);
	void registerSelection(sol::state &lua);

	// Called by tile modification functions to track changes
	void markTileForUndo(Tile* tile);

	// Implementation of the object helpers below, keyed by the object's address
	void noteTileObjectKey(std::uintptr_t object, const Tile* tile);
	void forgetTileObjectKey(std::uintptr_t object);
	void markObjectKeyForUndo(std::uintptr_t object);

	// Called when a tile's item, creature or spawn is handed to a script, so
	// that a later change to that object can find its tile.
	template <typename T>
	void noteTileObject(const T* object, const Tile* tile) {
		noteTileObjectKey(reinterpret_cast<std::uintptr_t>(object), tile);
	}

	// Called when a script removes an item, creature or spawn, so that another
	// object later given the same address cannot match the old tile.
	template <typename T>
	void forgetTileObject(const T* object) {
		forgetTileObjectKey(reinterpret_cast<std::uintptr_t>(object));
	}

	// Called by item, creature and spawn setters before they change the object.
	// Inside app.transaction, the object's tile joins the undo step; outside it,
	// the map is marked as changed.
	template <typename T>
	void markObjectForUndo(const T* object) {
		markObjectKeyForUndo(reinterpret_cast<std::uintptr_t>(object));
	}

	// Frees the tiles that rolled-back transactions took off the map. Only safe
	// once no script can still hold their items, creatures or spawns, that is
	// after the Lua state is gone.
	void releaseRolledBackTiles();

	// Called right after a script's spawn is added to the map's spawn coverage (+1) and
	// right before one is removed (-1), so that a rollback can put the counts back.
	void noteSpawnCoverage(const Tile* tile, int delta);

	void registerColor(sol::state &lua);
	void registerCreature(sol::state &lua);
	void registerBrush(sol::state &lua);
	void registerImage(sol::state &lua);
	void registerJson(sol::state &lua);
	void registerHttp(sol::state &lua);

	// Procedural generation APIs
	void registerNoise(sol::state &lua);
	void registerAlgo(sol::state &lua);
	void registerGeo(sol::state &lua);
}

#endif // RME_LUA_API_H
