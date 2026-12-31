// Runs source/lua/lua_held_tiles.cpp and the push functions of source/lua/lua_object_push.h with a real
// Lua state and sol2. Built and run by lua_held_tiles_test.py, which puts a small tile.h next to
// them: its tiles, items, creatures and spawns count how many are alive.

#include "lua/lua_api.h"
#include "lua/lua_object_push.h"

#include <atomic>
#include <cstdio>
#include <string>
#include <thread>

namespace {
	int failures = 0;

	void check(bool condition, const std::string &what) {
		std::printf("%s %s\n", condition ? "ok  " : "FAIL", what.c_str());
		failures += condition ? 0 : 1;
	}

	std::unique_ptr<Tile> makeTile(int id) {
		auto tile = std::make_unique<Tile>();
		tile->ground = new Item(id);
		tile->items.push_back(new Item(id + 1));
		tile->monsters.push_back(new Monster(id + 2));
		tile->spawnMonster = new SpawnMonster(id + 3);
		return tile;
	}

	// More than enough to make lua_held_tiles.cpp look for unused tiles
	void discardMany() {
		for (int i = 0; i < 20000; ++i) {
			LuaAPI::discardTile(makeTile(i));
		}
		LuaAPI::freeUnusedTiles();
	}

	void registerTypes(sol::state &lua, Tile*&current) {
		lua.open_libraries(sol::lib::base, sol::lib::coroutine, sol::lib::table);
		lua.new_usertype<Item>("Item", sol::no_constructor, "id", sol::property([](const Item &item) { return item.id; }));
		lua.new_usertype<Monster>("Creature", sol::no_constructor, "id", sol::property([](Monster* monster) { return monster->id; }));
		lua.new_usertype<SpawnMonster>("Spawn", sol::no_constructor, "id", sol::property([](SpawnMonster* spawn) { return spawn->id; }));
		// The ways the editor hands objects out: property, method, table and iterator
		lua.new_usertype<Tile>(
			"Tile", sol::no_constructor,
			"ground", sol::property([](Tile* tile) -> Item* { return tile->ground; }),
			"creature", sol::property([](Tile* tile) -> Monster* { return tile->monsters.back(); }),
			"spawn", sol::property([](Tile* tile) -> SpawnMonster* { return tile->spawnMonster; }),
			"nothing", sol::property([](Tile*) -> Item* { return nullptr; }),
			"items", sol::property([](Tile* tile, sol::this_state state) {
				sol::table items = sol::state_view(state).create_table();
				items[1] = tile->items.front();
				return items;
			})
		);
		lua["getTile"] = [&current]() -> Tile* { return current; };
		lua["nextTile"] = [&current](sol::this_state state) {
			sol::state_view view(state);
			return std::make_tuple(sol::make_object(view, current), sol::make_object(view, current));
		};
	}

	// Lets a script keep one object of a tile, discards the tile and reads the object again
	void checkKept(sol::state &lua, Tile*&current, const std::string &script, const std::string &read, int expected) {
		const auto destroyed = std::make_shared<bool>(false);
		auto tile = makeTile(1000);
		tile->destroyed = destroyed;
		current = tile.get();
		lua.safe_script(script);
		LuaAPI::discardTile(std::move(tile));
		discardMany();
		check(liveTiles < 20000, "unused tiles are freed: " + script);
		const bool kept = !*destroyed;
		check(kept, "the tile is kept: " + script);
		if (kept) {
			check(lua.safe_script("return " + read).get<int>() == expected, "the script reads it: " + read);
		}
		lua.safe_script("held = nil");
		discardMany();
		check(*destroyed, "the tile is freed once the script lets it go: " + script);
	}

	// Lua may run a finalizer at any allocation, also while the first object is noted. Different
	// numbers of live objects make it run at different points.
	void checkFinalizerDuringFirstObject() {
		int lost = 0;
		for (int objects = 0; objects < 50; ++objects) {
			{
				sol::state lua;
				Tile* current = nullptr;
				registerTypes(lua, current);
				const auto destroyed = std::make_shared<bool>(false);
				auto tile = makeTile(1000);
				tile->destroyed = destroyed;
				current = tile.get();
				auto other = makeTile(1);
				lua["getOther"] = [&other]() -> Tile* { return other.get(); };
				lua["objects"] = objects;
				lua.safe_script(R"(
					collectgarbage()
					collectgarbage("stop")
					setmetatable({}, { __gc = function() held = getTile() end })
					local live = {}
					for i = 1, objects do live[i] = {} end
					collectgarbage("incremental", 100, 400, 3)
					collectgarbage("restart")
					local first = getOther()
					collectgarbage()
				)");
				LuaAPI::discardTile(std::move(tile));
				LuaAPI::discardTile(std::move(other));
				discardMany();
				lost += *destroyed ? 1 : 0;
			}
			LuaAPI::releaseDiscardedTiles();
		}
		check(lost == 0, "a tile that a finalizer gets during the first object is kept, lost " + std::to_string(lost));
	}
}

int main() {
	LuaAPI::discardTile(makeTile(1));
	check(liveTiles == 0 && liveObjects == 0, "without scripts a tile is freed at once");

	for (int round = 0; round < 2; ++round) {
		{
			sol::state lua;
			Tile* current = nullptr;
			registerTypes(lua, current);

			// The first object goes to a coroutine that ends and is collected
			auto first = makeTile(1);
			current = first.get();
			lua.safe_script("coroutine.wrap(function() local tile = getTile() end)() collectgarbage()");
			check(lua.safe_script("return getTile().nothing == nil").get<bool>(), "a null object is nil");
			LuaAPI::discardTile(std::move(first));

			checkKept(lua, current, "held = getTile()", "held.ground.id", 1000);
			checkKept(lua, current, "held = getTile().ground", "held.id", 1000);
			checkKept(lua, current, "held = getTile().items", "held[1].id", 1001);
			checkKept(lua, current, "held = getTile().creature", "held.id", 1002);
			checkKept(lua, current, "held = getTile().spawn", "held.id", 1003);
			checkKept(lua, current, "held = nextTile()", "held.ground.id", 1000);
			checkKept(lua, current, "local item = getTile().ground held = function() return item.id end", "held()", 1000);

			// A finalizer may discard tiles itself while the unused ones are looked for
			lua["discardOne"] = [] { LuaAPI::discardTile(makeTile(1)); };
			lua.safe_script("setmetatable({}, { __gc = function() discardOne() finalized = true end })");
			discardMany();
			check(lua["finalized"].get<bool>(), "a finalizer can discard a tile");

			// Closing a map discards its tiles on another thread while scripts go on
			// It goes on until the scripts ran some rounds, so both really overlap
			std::atomic<bool> closing = true;
			std::atomic<int> rounds = 0;
			std::thread closeMap([&closing, &rounds] {
				for (int i = 0; i < 50000 || rounds < 100; ++i) {
					LuaAPI::discardTile(makeTile(i));
				}
				closing = false;
			});
			auto open = makeTile(1000);
			current = open.get();
			bool readRight = true;
			while (closing) {
				readRight = readRight && lua.safe_script("local tile = getTile() return tile.ground.id + tile.items[1].id").get<int>() == 2001;
				LuaAPI::freeUnusedTiles();
				++rounds;
			}
			closeMap.join();
			check(readRight && rounds >= 100, "scripts run while another thread discards tiles");
			discardMany();
			check(liveTiles < 20000, "the tiles of the other thread are freed");

			auto last = makeTile(1);
			current = last.get();
			lua.safe_script("held = getTile()");
			LuaAPI::discardTile(std::move(last));
		}
		LuaAPI::releaseDiscardedTiles();
		check(liveTiles == 0 && liveObjects == 0, "closing Lua frees everything");
		LuaAPI::discardTile(makeTile(1));
		check(liveTiles == 0, "after that a tile is freed at once again");
	}

	checkFinalizerDuringFirstObject();

	std::puts(failures == 0 ? "all checks passed" : "some checks failed");
	return failures == 0 ? 0 : 1;
}
