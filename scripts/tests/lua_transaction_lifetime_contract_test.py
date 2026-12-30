#!/usr/bin/env python3
"""Check that app.transaction keeps the objects a script holds alive, without compiling RME.

A script can hold an item, creature or spawn it got from a tile and keep using it after
app.transaction ends. The transaction snapshots each tile before the first change, and on
commit or rollback one of the two tiles leaves the map. These checks pin that the live tile
(the one the script's objects belong to) is moved, never copied and deleted, and that the
setters and remove paths keep the object-to-tile notes in step.
"""

import argparse
from pathlib import Path
import re
import subprocess
import unittest


ROOT = Path(__file__).resolve().parents[2]
SOURCE_REF = None


def read_source(path):
    if SOURCE_REF:
        return subprocess.check_output(
            ["git", "show", f"{SOURCE_REF}:{path}"], cwd=ROOT, text=True
        )
    return (ROOT / path).read_text(encoding="utf-8")


def method_body(source, signature):
    """Return the body of the first function whose header starts with signature."""
    start = source.index(signature)
    open_brace = source.index("{", start)
    depth = 0
    for index in range(open_brace, len(source)):
        if source[index] == "{":
            depth += 1
        elif source[index] == "}":
            depth -= 1
            if depth == 0:
                return source[open_brace + 1:index]
    raise AssertionError(f"unbalanced braces after {signature!r}")


class LuaTransactionLifetimeContractTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = read_source("source/lua/lua_api_app.cpp")
        cls.api = read_source("source/lua/lua_api.h")
        cls.tile = read_source("source/lua/lua_api_tile.cpp")
        cls.item = read_source("source/lua/lua_api_item.cpp")
        cls.creature = read_source("source/lua/lua_api_creature.cpp")
        cls.action = read_source("source/action.cpp")
        cls.engine = read_source("source/lua/lua_engine.cpp")
        cls.commit = method_body(cls.app, "void commit()")
        cls.rollback = method_body(cls.app, "void rollback()")

    def test_commit_hands_the_live_tile_to_the_change(self):
        # The snapshot goes back on the map and the live tile it replaced goes to the Change,
        # which swaps it in again when the action commits
        self.assertRegex(
            self.commit,
            r"Tile\* modifiedTile = editor->getMap\(\)\.swapTile\(pos, originalTile\.release\(\)\);",
        )
        self.assertIn("action->addChange(new Change(modifiedTile));", self.commit)
        self.assertNotIn("deepCopy", self.commit)
        self.assertNotRegex(self.commit, r"\bdelete\b")
        self.assertNotIn("unique_ptr<Tile>", self.commit)

    def test_commit_keeps_the_snapshot_as_the_undo_tile(self):
        # The undo tile is the snapshot taken before the first change, never a later copy
        mark = method_body(self.app, "void markTileModified(Tile* tile)")
        self.assertIn("if (!originalTiles.contains(key))", mark)
        self.assertIn("originalTiles[key].reset(tile->deepCopy(editor->getMap()));", mark)

    def test_rollback_keeps_the_live_tile_alive(self):
        self.assertIn("swapTile(pos, originalTile.release())", self.rollback)
        self.assertIn("discardTile(std::move(modifiedTile));", self.rollback)
        self.assertNotRegex(self.rollback, r"\bdelete\b")

    def test_a_script_error_rolls_the_transaction_back(self):
        # With SOL_ALL_SAFETIES_ON the call is protected: an error comes back in the result
        # instead of as an exception, so the result must be checked before commit()
        body = method_body(self.app, "static void transaction(")
        self.assertIn("sol::protected_function func", self.app.split("static void transaction(", 1)[1].split(")", 1)[0])
        check = body.index("!result.valid()")
        self.assertLess(body.index("= func();"), check)
        self.assertLess(check, body.index("throw error;"))
        self.assertLess(body.index("throw error;"), body.index("trans.commit();"))
        self.assertIn("catch (const sol::error &) {\n\t\t\ttrans.rollback();", body)

    def test_discarded_tiles_wait_for_the_scripts_that_hold_them(self):
        # lua_held_tiles_test.py runs the rules of discardTile itself
        clear = method_body(self.action, "void Change::clear()")
        self.assertIn("LuaAPI::discardTile(std::unique_ptr<Tile>(reinterpret_cast<Tile*>(data)));", clear)
        self.assertNotIn("delete reinterpret_cast<Tile*>", self.action)

        shutdown = method_body(self.engine, "void LuaEngine::shutdown()")
        self.assertLess(
            shutdown.index("lua = sol::state();"),
            shutdown.index("LuaAPI::releaseDiscardedTiles();"),
        )

    def test_unused_tiles_are_looked_for_between_edits(self):
        # A closed map discards its tiles on its own thread, where Lua must not run
        held = read_source("source/lua/lua_held_tiles.cpp")
        discard = method_body(held, "void discardTile(")
        self.assertNotIn("lua_", discard)
        self.assertNotIn("collectHeldObjects", discard)
        idle = method_body(read_source("source/application.cpp"), "void MainFrame::OnIdle(")
        self.assertIn("LuaAPI::freeUnusedTiles();", idle)
        body = method_body(self.app, "static void transaction(")
        self.assertLess(body.index("freeUnusedTiles();"), body.index("trans.begin(editor);"))

    def test_every_file_that_hands_objects_out_sees_the_push_functions(self):
        # One file without them can make the linker drop them for the others too
        pointer = re.compile(r"\b(Tile|Item|Monster|SpawnMonster)\s*\*")
        names = [path.name for path in (ROOT / "source/lua").glob("*.cpp") if path.name != "lua_held_tiles.cpp"]
        files = [name for name in names if pointer.search(read_source(f"source/lua/{name}"))]
        self.assertIn("lua_script_manager.cpp", files)
        for name in files:
            self.assertIn('#include "lua_object_push.h"', read_source(f"source/lua/{name}"), name)
        push = read_source("source/lua/lua_object_push.h")
        for name in ("Tile", "Item", "Monster", "SpawnMonster"):
            self.assertIn(f"inline int sol_lua_push(sol::types<{name}*>", push)

    def test_objects_handed_out_inside_a_transaction_find_their_tile(self):
        self.assertIn("noteTileObject(object, tile);", method_body(self.tile, "static T* handOut("))
        self.assertGreaterEqual(self.tile.count("handOut(tile, "), 4)
        mark = method_body(self.app, "void markObjectKeyForUndo(std::uintptr_t object)")
        self.assertIn("transaction.tileOfObject(object)", mark)
        self.assertIn("transaction.markTileModified(tile);", mark)
        self.assertIn("editor->getMap().markChanged();", mark)

    def test_an_object_without_a_known_tile_still_marks_the_map(self):
        # Inside a transaction, an object fetched before it began gets no undo step, but the
        # change must still leave the map unsaved, as it does outside a transaction
        mark = method_body(self.app, "void markObjectKeyForUndo(std::uintptr_t object)")
        inside = method_body(mark, "if (transaction.isActive())")
        self.assertIn("transaction.markTileModified(tile);", inside)
        self.assertLess(inside.index("transaction.markTileModified(tile);"), inside.index("markChanged();"))
        self.assertIn("} else if (Editor* editor = g_gui.GetCurrentEditor()) {", inside)

    def test_spawn_coverage_is_counted_once(self):
        # Spawn coverage counts live on tile locations, so swapping the snapshots back does not
        # restore them. Every coverage change a script makes is logged. Rollback undoes the log,
        # and so does commit, before the action applies the spawn changes through Map again.
        self.assertIn("undoSpawnCoverageChanges();", self.rollback)
        self.assertLess(self.commit.index("undoSpawnCoverageChanges();"),
                        self.commit.index("batch->addAndCommitAction(action.release());"))
        undo = method_body(self.app, "void undoSpawnCoverageChanges()")
        self.assertIn("spawnCoverageChanges.rbegin()", undo)
        self.assertIn("decreaseSpawnMonsterCount()", undo)
        self.assertIn("increaseSpawnCount()", undo)
        for call in re.finditer(r"map\.(addSpawnMonster|removeSpawnMonster)\(tile\);", self.tile):
            if call.group(1) == "addSpawnMonster":
                self.assertTrue(
                    self.tile[call.end():].lstrip().startswith("noteSpawnCoverage(tile, +1);"),
                    "addSpawnMonster without noteSpawnCoverage(tile, +1) after it",
                )
            else:
                self.assertTrue(
                    self.tile[:call.start()].rstrip().endswith("noteSpawnCoverage(tile, -1);"),
                    "removeSpawnMonster without noteSpawnCoverage(tile, -1) before it",
                )
        self.assertEqual(self.tile.count("noteSpawnCoverage("), 3)

    def test_removing_an_item_of_another_tile_keeps_its_note(self):
        remove_item = method_body(self.tile, "static bool removeItemFromTile(")
        check = remove_item.index("std::ranges::find(tile->items, itemToRemove)")
        self.assertLess(check, remove_item.index("markTileForUndo(tile);"))
        self.assertLess(check, remove_item.index("forgetTileObject(itemToRemove);"))

    def test_object_keys_are_addresses_not_void_pointers(self):
        self.assertIn("std::unordered_map<std::uintptr_t, Position> objectTiles;", self.app)
        self.assertNotRegex(self.api + self.app, r"const void\* object")
        for helper in ("noteTileObject", "forgetTileObject", "markObjectForUndo"):
            self.assertRegex(
                self.api,
                rf"template <typename T>\s+void {helper}\(const T\* object",
            )

    def test_setters_mark_the_object_before_changing_it(self):
        # Every item, creature and spawn mutator the API exposes snapshots the tile first
        for name, source, mutator in (
            ("item", self.item, r"\bitem\.(set\w+|doRotate)\("),
            ("creature", self.creature, r"\bm->(set\w+)\("),
            ("spawn", self.creature, r"\bs->(set\w+)\("),
        ):
            calls = list(re.finditer(mutator, source))
            self.assertTrue(calls, f"no {name} setters found")
            for call in calls:
                before = source[max(0, call.start() - 1000):call.start()]
                lambda_start = max(before.rfind("[]("), before.rfind("[require_u16]("))
                self.assertGreaterEqual(lambda_start, 0, f"{name} setter {call.group(0)} outside a lambda")
                self.assertIn(
                    "markObjectForUndo(", before[lambda_start:],
                    f"{name} setter {call.group(0)} changes the object without markObjectForUndo",
                )

    def test_removed_objects_are_forgotten_before_they_are_deleted(self):
        remove_item = method_body(self.tile, "static bool removeItemFromTile(")
        self.assertLess(remove_item.index("forgetTileObject(itemToRemove);"),
                        remove_item.index("tile->removeItem(itemToRemove)"))
        for function in ("static bool removeTileCreature(", "static Monster* setTileCreature("):
            body = method_body(self.tile, function)
            self.assertLess(body.index("forgetTileMonsters(tile);"), body.index("tile->clearMonsters();"))
        remove_spawn = method_body(self.tile, "static bool removeTileSpawn(")
        self.assertLess(remove_spawn.index("forgetTileObject(tile->spawnMonster);"),
                        remove_spawn.index("tile->clearSpawnMonster();"))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source-ref", help="Read tracked source at a Git revision instead of the working tree")
    arguments, unittest_arguments = parser.parse_known_args()
    SOURCE_REF = arguments.source_ref
    unittest.main(argv=[__file__, *unittest_arguments])
