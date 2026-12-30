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

#ifndef RME_LUA_OBJECT_PUSH_H
#define RME_LUA_OBJECT_PUSH_H

#include "lua_held_tiles.h"
#include "../item.h"
#include "../monster.h"
#include "../spawn_monster.h"
#include "../tile.h"

#include <sol/sol.hpp>

namespace LuaAPI {
	// Pushes the object as sol2 does by default, and notes that a script holds it
	template <typename T>
	int pushHeldObject(lua_State* L, T* object) {
		const int pushed = sol::stack::push<sol::detail::as_pointer_tag<T>>(L, object);
		if (object) {
			noteHeldObject(L, object);
		}
		return pushed;
	}
}

// sol2 calls these for every pointer to one of these types that it gives to Lua.
// Include this header in every file that does so. It needs the complete types.
inline int sol_lua_push(sol::types<Tile*>, lua_State* L, Tile* tile) {
	return LuaAPI::pushHeldObject(L, tile);
}

inline int sol_lua_push(sol::types<Item*>, lua_State* L, Item* item) {
	return LuaAPI::pushHeldObject(L, item);
}

inline int sol_lua_push(sol::types<Monster*>, lua_State* L, Monster* monster) {
	return LuaAPI::pushHeldObject(L, monster);
}

inline int sol_lua_push(sol::types<SpawnMonster*>, lua_State* L, SpawnMonster* spawn) {
	return LuaAPI::pushHeldObject(L, spawn);
}

#endif // RME_LUA_OBJECT_PUSH_H
