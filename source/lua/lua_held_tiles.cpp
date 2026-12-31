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

#include "main.h"
#include "lua_held_tiles.h"
#include "../tile.h"

#include <lua.hpp>
#include <algorithm>
#include <iterator>
#include <mutex>
#include <unordered_set>
#include <vector>

namespace {
	// Discarded tiles that may pile up before Lua is asked which ones are still in use
	constexpr size_t MIN_DISCARDED_LIMIT = 4096;

	// Its address is the registry key of the table of held objects
	const char heldObjectsKey = 0;

	// Set once a script gets its first object. Written only by the main thread.
	lua_State* mainState = nullptr;
	std::vector<std::unique_ptr<Tile>> discardedTiles;
	// Guards writes to mainState, its reads on other threads, and discardedTiles.
	// Never held while Lua runs or a tile is freed.
	std::mutex discardMutex;

	// Used only by the main thread
	size_t discardedLimit = MIN_DISCARDED_LIMIT;

	// Collects the Lua garbage and returns the objects that scripts can still reach
	std::unordered_set<const void*> collectHeldObjects(lua_State* L) {
		lua_gc(L, LUA_GCCOLLECT);

		std::unordered_set<const void*> held;
		luaL_checkstack(L, 3, nullptr);
		lua_rawgetp(L, LUA_REGISTRYINDEX, &heldObjectsKey);
		lua_pushnil(L);
		while (lua_next(L, -2) != 0) {
			held.insert(lua_touserdata(L, -1));
			lua_pop(L, 1);
		}
		lua_pop(L, 1);
		return held;
	}

	bool isHeld(const Tile &tile, const std::unordered_set<const void*> &held) {
		const auto contains = [&held](const void* object) { return held.contains(object); };
		return contains(&tile) || contains(tile.ground) || contains(tile.spawnMonster)
			|| std::ranges::any_of(tile.items, contains) || std::ranges::any_of(tile.monsters, contains);
	}
}

namespace LuaAPI {
	void noteHeldObject(lua_State* L, const void* object) {
		luaL_checkstack(L, 4, nullptr);
		if (!mainState) {
			// The value is the key and the table is weak, so the table does not keep it alive
			lua_createtable(L, 0, 0);
			lua_createtable(L, 0, 1);
			lua_pushliteral(L, "k");
			lua_setfield(L, -2, "__mode");
			lua_setmetatable(L, -2);
			if (mainState) {
				// Making the table ran a finalizer that got an object first. Keep its table.
				lua_pop(L, 1);
			} else {
				lua_rawsetp(L, LUA_REGISTRYINDEX, &heldObjectsKey);

				// L may be a coroutine, which can be gone later
				lua_rawgeti(L, LUA_REGISTRYINDEX, LUA_RIDX_MAINTHREAD);
				{
					const std::scoped_lock lock(discardMutex);
					mainState = lua_tothread(L, -1);
				}
				lua_pop(L, 1);
			}
		}

		lua_rawgetp(L, LUA_REGISTRYINDEX, &heldObjectsKey);
		lua_pushvalue(L, -2);
		lua_pushlightuserdata(L, const_cast<void*>(object));
		lua_rawset(L, -3);
		lua_pop(L, 1);
	}

	void discardTile(std::unique_ptr<Tile> tile) {
		const std::scoped_lock lock(discardMutex);
		if (mainState && tile) {
			discardedTiles.push_back(std::move(tile));
		}
		// Otherwise the tile is freed when the caller's argument goes away, after the lock
	}

	void freeUnusedTiles() {
		std::vector<std::unique_ptr<Tile>> tiles;
		{
			const std::scoped_lock lock(discardMutex);
			if (!mainState || discardedTiles.size() < discardedLimit) {
				return;
			}
			tiles.swap(discardedTiles);
		}

		const auto held = collectHeldObjects(mainState);
		std::erase_if(tiles, [&held](const auto &tile) { return !isHeld(*tile, held); });
		// Collecting costs as much as the script holds, so wait longer when it holds a lot
		discardedLimit = std::max({ MIN_DISCARDED_LIMIT, tiles.size() * 2, held.size() });

		const std::scoped_lock lock(discardMutex);
		std::ranges::move(tiles, std::back_inserter(discardedTiles));
	}

	void releaseDiscardedTiles() {
		std::vector<std::unique_ptr<Tile>> tiles;
		{
			const std::scoped_lock lock(discardMutex);
			mainState = nullptr;
			tiles.swap(discardedTiles);
		}
		discardedLimit = MIN_DISCARDED_LIMIT;
	}
}
