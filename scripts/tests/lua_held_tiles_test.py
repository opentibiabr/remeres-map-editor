#!/usr/bin/env python3
"""Build and run the test of tiles that scripts still hold after they leave the undo history.

lua_held_tiles_test.cpp runs source/lua/lua_held_tiles.cpp and the push functions of
source/lua/lua_object_push.h with a real Lua state and sol2. Only the map objects are replaced, by the
small ones below that count how many are alive.

Needs a C++20 compiler, sol2 and Lua 5.4. Give their folders with --include and the Lua library
with --lua-library, for example from vcpkg_installed.
"""

import argparse
import os
from pathlib import Path
import shlex
import shutil
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
ARGUMENTS = argparse.Namespace(cxx=None, include=[], lua_library=None)

TILE_HEADER = """
#pragma once
#include <atomic>
#include <vector>
inline std::atomic<int> liveTiles = 0;
inline std::atomic<int> liveObjects = 0;
struct TestObject {
	explicit TestObject(int id) : id(id) { ++liveObjects; }
	~TestObject() { id = -1; --liveObjects; }
	int id;
};
class Item : public TestObject { using TestObject::TestObject; };
class Monster : public TestObject { using TestObject::TestObject; };
class SpawnMonster : public TestObject { using TestObject::TestObject; };
class Tile {
public:
	Tile() { ++liveTiles; }
	~Tile() {
		for (Item* item : items) { delete item; }
		for (Monster* monster : monsters) { delete monster; }
		delete ground;
		delete spawnMonster;
		destroyed = true;
		--liveTiles;
	}
	// The memory is never given back, so the test can ask whether a tile was destroyed
	static void operator delete(void*) { }
	volatile bool destroyed = false;
	Item* ground = nullptr;
	std::vector<Item*> items;
	std::vector<Monster*> monsters;
	SpawnMonster* spawnMonster = nullptr;
};
"""


class LuaHeldTilesTest(unittest.TestCase):
    def test_tiles_live_as_long_as_a_script_holds_them(self):
        cxx = ARGUMENTS.cxx or os.environ.get("CXX") or next(
            filter(None, map(shutil.which, ["c++", "g++", "clang++"])), None
        )
        if not cxx or not ARGUMENTS.lua_library:
            self.skipTest("needs a C++ compiler and --lua-library")

        with tempfile.TemporaryDirectory(prefix="rme-lua-held-") as work:
            source = Path(work) / "source"
            (source / "lua").mkdir(parents=True)
            for name in ("lua_api.h", "lua_held_tiles.h", "lua_held_tiles.cpp", "lua_object_push.h"):
                shutil.copy(ROOT / "source/lua" / name, source / "lua")
            (source / "main.h").write_text("", encoding="utf-8")
            (source / "tile.h").write_text(TILE_HEADER, encoding="utf-8")
            for name in ("item.h", "monster.h", "spawn_monster.h"):
                (source / name).write_text('#include "tile.h"\n', encoding="utf-8")

            binary = Path(work) / "lua_held_tiles_test.exe"
            build = subprocess.run(
                [cxx, *shlex.split(os.environ.get("CXXFLAGS", "")), "-std=c++20", "-O1", "-pthread",
                 "-DSOL_ALL_SAFETIES_ON=1", "-DSOL_USING_CXX_LUA_HPP=1", f"-I{source}",
                 *(f"-I{folder}" for folder in ARGUMENTS.include),
                 str(ROOT / "scripts/tests/lua_held_tiles_test.cpp"),
                 str(source / "lua/lua_held_tiles.cpp"),
                 ARGUMENTS.lua_library, "-o", str(binary)],
                capture_output=True, text=True,
            )
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            run = subprocess.run([str(binary)], capture_output=True, text=True, timeout=120)
            print(run.stdout, end="")
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("all checks passed", run.stdout)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--cxx", help="C++ compiler to use (default: $CXX, c++, g++ or clang++)")
    parser.add_argument("--include", action="append", default=[], help="folder with sol/sol.hpp or lua.hpp")
    parser.add_argument("--lua-library", help="Lua library file to link")
    ARGUMENTS, unittest_arguments = parser.parse_known_args()
    unittest.main(argv=[__file__, *unittest_arguments])
