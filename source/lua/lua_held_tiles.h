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

#ifndef RME_LUA_HELD_TILES_H
#define RME_LUA_HELD_TILES_H

#include <memory>

struct lua_State;
class Tile;

namespace LuaAPI {
	// Notes the tile, item, creature or spawn at the top of the Lua stack, which wraps object.
	// The note goes away when Lua collects the value.
	void noteHeldObject(lua_State* L, const void* object);

	// Takes a tile that left the undo history or was rolled back. It is freed at once when no
	// script ever got an object, else by freeUnusedTiles. Safe on any thread: a closed map is
	// deleted on its own thread. It never runs Lua.
	void discardTile(std::unique_ptr<Tile> tile);

	// When enough discarded tiles wait, frees those that no script holds, nor anything on them.
	// It collects the Lua garbage, which can run script code, so call it only on the main
	// thread and not in the middle of an edit. The idle main window and app.transaction do.
	void freeUnusedTiles();

	// Frees every tile still waiting. Call it only after the Lua state is closed.
	void releaseDiscardedTiles();
}

#endif // RME_LUA_HELD_TILES_H
