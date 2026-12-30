#!/usr/bin/env python3
"""Behavior of the Cyclopedia pack tools on synthetic data; no editor is run.

Standard library only, except the validator cases, which are skipped without numpy and Pillow.
"""

import contextlib
import hashlib
import importlib.util
import io
import json
from pathlib import Path
import struct
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.dont_write_bytecode = True
sys.path.insert(0, str(ROOT / "tools" / "cyclopedia"))

import export_map_pack  # noqa: E402
import finalize_pack  # noqa: E402
import mapkit  # noqa: E402
import validate_pack  # noqa: E402

IMAGING = all(importlib.util.find_spec(name) for name in ("numpy", "PIL"))


def varint(value):
    out = bytearray()
    while True:
        byte = value & 0x7F
        value >>= 7
        out.append(byte | (0x80 if value else 0))
        if not value:
            return bytes(out)


def number(field, value):
    return varint(field << 3) + varint(value)


def message(field, payload):
    return varint(field << 3 | 2) + varint(len(payload)) + payload


def coordinate(x, y, z):
    return number(1, x) + number(2, y) + number(3, z)


def descriptor(kind, x, y, z, name, size=512):
    return (number(1, kind) + message(2, coordinate(x, y, z)) + message(3, name.encode())
            + number(4, size) + number(5, size) + varint(7 << 3 | 1) + struct.pack("<d", 0.03125))


def map_data(descriptors, navigation, top_left, bottom_right):
    return (b"".join(message(3, d) for d in descriptors) + message(4, coordinate(*top_left))
            + message(5, coordinate(*bottom_right)) + b"".join(message(6, d) for d in navigation))


def write_client(folder, data, files):
    assets = folder / "assets"
    assets.mkdir(parents=True)
    name = f"map-{hashlib.sha256(data).hexdigest()}.dat"
    (assets / name).write_bytes(data)
    (assets / "catalog-content.json").write_text(json.dumps([{"type": "map", "file": name}]))
    for file_name, content in files.items():
        (assets / file_name).write_bytes(content)


def quiet(function, *args):
    with contextlib.redirect_stdout(io.StringIO()):
        return function(*args)


class PackToolsTest(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.published = self.root / "published"
        self.export = self.root / "export"
        write_client(self.published, map_data([descriptor(2, 0, 0, 7, "minimap-old")], [], (10, 10, 0), (20, 20, 7)),
                     {"minimap-old": b"old", "sprites.bin": b"same"})
        new = map_data([descriptor(2, 0, 0, 7, "minimap-new")], [descriptor(2, 0, 0, 7, "navigation-new")],
                       (1, 1, 0), (99, 99, 7))
        write_client(self.export, new, {"minimap-new": b"new", "navigation-new": b"nav", "sprites.bin": b"same"})

    def active(self):
        _, name = mapkit.active_map(str(self.export / "assets"))
        data = (self.export / "assets" / name).read_bytes()
        self.assertEqual(name, f"map-{hashlib.sha256(data).hexdigest()}.dat")
        return data, mapkit.map_catalog(str(self.export / "assets" / name))[1]

    def test_keeps_published_bounds_and_navigation_by_default(self):
        self.assertEqual(quiet(finalize_pack.finalize, str(self.export), str(self.published)), [])
        data, bounds = self.active()
        self.assertEqual((bounds[4][1], bounds[5][1]), (10, 20))
        self.assertEqual(mapkit.referenced(data), {"minimap-new", "navigation-new"})

    def test_drops_navigation_and_keeps_editor_bounds_on_request(self):
        self.assertEqual(quiet(finalize_pack.finalize, str(self.export), str(self.published), True, True), [])
        data, bounds = self.active()
        self.assertEqual((bounds[4][1], bounds[5][1]), (1, 99))
        self.assertEqual(mapkit.referenced(data), {"minimap-new"})
        self.assertFalse((self.export / "assets" / "navigation-new").exists())

    def test_reports_changes_outside_map_data_and_missing_files(self):
        (self.export / "assets" / "sprites.bin").write_bytes(b"changed")
        (self.export / "assets" / "minimap-new").unlink()
        failures = " ".join(quiet(finalize_pack.finalize, str(self.export), str(self.published)))
        self.assertIn("sprites.bin", failures)
        self.assertIn("missing", failures)

    def test_map_names_outside_assets_are_not_map_data(self):
        (self.export / "map-config.json").write_text("{}")
        failures = " ".join(quiet(finalize_pack.finalize, str(self.export), str(self.published)))
        self.assertIn("map-config.json", failures)

    def test_only_the_map_entry_of_the_catalog_may_change(self):
        def write(client, extra):
            path = client / "assets" / "catalog-content.json"
            entries = [entry for entry in json.loads(path.read_text()) if entry["type"] == "map"]
            path.write_text(json.dumps(extra + entries))

        entries = [{"type": "appearances", "file": "appearances.dat"}, {"type": "sprite", "file": "a", "area": 1}]
        write(self.published, entries)
        write(self.export, entries[::-1])
        self.assertEqual(quiet(finalize_pack.finalize, str(self.export), str(self.published)), [])
        write(self.export, [dict(entries[0], file="appearances-missing.dat"), entries[1]])
        failures = " ".join(quiet(finalize_pack.finalize, str(self.export), str(self.published)))
        self.assertIn("catalog entries", failures)

    def test_tile_color_follows_the_drawing_order_of_the_editor(self):
        item = lambda item_id, color, flag=b"": message(
            1, number(1, item_id) + message(3, flag + message(30, number(1, color))))
        table = self.export / "appearances.dat"
        table.write_bytes(item(1, 24, message(1, b"")) + item(2, 51) + item(3, 60, number(2, 1))
                          + item(4, 70, number(4, 1)) + item(5, 80, message(1, b"")) + item(6, 0))
        ap = mapkit.appearances(str(table))
        for items, color in (([1, 2], 51), ([1, 2, 3], 51), ([1, 4, 3], 70), ([1, 3, 5], 60), ([1, 5], 80),
                             ([1, 6], 24), ([1, 999], 24), ([], 0)):
            with self.subTest(items=items):
                self.assertEqual(mapkit.tile_color(ap, items), color)

    def test_rejects_asset_names_with_a_folder(self):
        outside = self.export / "outside"
        outside.write_bytes(b"keep")
        for name in ("../outside", "..\\outside", "C:outside", "..", ""):
            data = map_data([descriptor(2, 0, 0, 7, "minimap-new")], [descriptor(2, 0, 0, 7, name)], (0, 0, 7), (1, 1, 7))
            with self.subTest(name=name), self.assertRaises(SystemExit):
                mapkit.referenced(data)
            with self.subTest(catalog=name), tempfile.TemporaryDirectory() as assets:
                Path(assets, "catalog-content.json").write_text(json.dumps([{"type": "map", "file": name}]))
                with self.assertRaises(SystemExit):
                    mapkit.active_map(assets)
        write_client(self.export / "bad", map_data([], [descriptor(2, 0, 0, 7, "../../outside")], (0, 0, 7), (1, 1, 7)), {})
        with self.assertRaises(SystemExit):
            quiet(finalize_pack.finalize, str(self.export / "bad"), str(self.published), True)
        self.assertEqual(outside.read_bytes(), b"keep")

    def test_counts_overlaps_per_floor(self):
        entry = {"type": 2, "x": 0, "y": 0, "z": 7, "w": 512, "h": 512, "scale": 0.03125}
        apart = dict(entry, x=512)
        other_floor = dict(entry, z=6)
        self.assertEqual(mapkit.count_overlaps([entry, apart, other_floor], 2), (3, 0))
        self.assertEqual(mapkit.count_overlaps([entry, dict(entry, x=256)], 2), (2, 1))

    def test_surface_minimap_is_at_world_position(self):
        self.assertEqual(mapkit.world_origin({"type": 2, "x": 100, "y": 100, "z": 6}), (100, 100))
        self.assertEqual(mapkit.world_origin({"type": 2, "x": 99, "y": 99, "z": 8}), (100, 100))
        self.assertEqual(mapkit.world_origin({"type": 1, "x": 101, "y": 101, "z": 6}), (100, 100))

    def test_reads_tiles_of_an_otbm_tree(self):
        node = lambda kind, props, children=b"": b"\xfe" + bytes([kind]) + props + children + b"\xff"
        item = node(6, struct.pack("<H", 200))
        tile = node(5, bytes([3, 4, 9]) + struct.pack("<H", 100), item)
        tree = node(0, b"", node(2, b"", node(4, struct.pack("<HHB", 1000, 2000, 7), tile)))
        tiles = []
        mapkit.walk_tiles(tree, lambda x, y, z, items: tiles.append((x, y, z, items)))
        self.assertEqual(tiles, [(1003, 2004, 7, [100, 200])])

    def test_every_map_of_the_import_folder_is_imported(self):
        world = self.root / "world"
        (world / "custom").mkdir(parents=True)
        for name in ("main.otbm", "custom/b.otbm", "custom/a.otbm", "custom/a-zones.xml"):
            (world / name).write_bytes(b"x")
        found = export_map_pack.imported_maps(str(world / "main.otbm"), None)
        self.assertEqual([Path(p).name for p in found], ["a.otbm", "b.otbm"])
        command = export_map_pack.editor_command("rme", "client", "main.otbm", found)
        self.assertEqual(command.count("--import"), 2)


    def test_output_folder_must_be_outside_the_published_one(self):
        published = str(self.published)
        self.assertTrue(export_map_pack.inside(str(self.published / "work"), published))
        self.assertTrue(export_map_pack.inside(published, published))
        self.assertFalse(export_map_pack.inside(published + "-new", published))


@unittest.skipUnless(IMAGING, "numpy and Pillow are required")
class ValidatorTest(unittest.TestCase):
    """One colored tile at (1003, 2004, 7), drawn by a chunk placed at (1000, 2000)."""

    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        ground = number(1, 100) + message(3, message(1, b"") + message(30, number(1, 24)))
        (self.root / "appearances.dat").write_bytes(message(1, ground))
        node = lambda kind, props, children=b"": b"\xfe" + bytes([kind]) + props + children + b"\xff"
        tile = node(5, bytes([3, 4, 9]) + struct.pack("<H", 100))
        area = node(4, struct.pack("<HHB", 1000, 2000, 7), tile)
        (self.root / "main.otbm").write_bytes(b"OTBM" + node(0, b"", node(2, b"", area)))

    def run_validator(self, drawn_at, bottom_right=(1599, 2599, 7), covered_with=None, imports=(), navigation=()):
        from PIL import Image

        image = Image.new("RGBA", (256, 256), (0, 0, 0, 0))
        image.putpixel(drawn_at, mapkit.rgb8(24) + (255,))
        picture = io.BytesIO()
        image.save(picture, "PNG")
        chunks = {"minimap-a.png": picture.getvalue()}
        if covered_with is not None:
            image.putpixel(drawn_at, mapkit.rgb8(covered_with) + (255,))
            cover = io.BytesIO()
            image.save(cover, "PNG")
            chunks["minimap-b.png"] = cover.getvalue()
        data = map_data([descriptor(2, 1000, 2000, 7, name, 256) for name in chunks], navigation, (0, 0, 0),
                        bottom_right)
        client = self.root / f"client-{len(list(self.root.iterdir()))}"
        write_client(client, data, chunks)
        return quiet(validate_pack.validate, str(client / "assets"), str(self.root / "appearances.dat"),
                     [str(self.root / "main.otbm"), *imports])

    def test_accepts_a_chunk_that_matches_the_map(self):
        self.assertEqual(self.run_validator((3, 4)), [])

    def test_rejects_a_shifted_chunk(self):
        failures = " ".join(self.run_validator((4, 5)))
        self.assertIn("ghost", failures)
        self.assertIn("missing", failures)

    def test_a_later_overlapping_chunk_hides_the_earlier_one(self):
        failures = " ".join(self.run_validator((3, 4), covered_with=mapkit.WATER_COLOR))
        self.assertIn("overlapping", failures)
        self.assertIn("missing", failures)

    def test_rejects_a_missing_navigation_file(self):
        failures = self.run_validator((3, 4), navigation=[descriptor(2, 1000, 2000, 7, "navigation-gone")])
        self.assertIn("absent", " ".join(failures))

    def test_a_tile_replaced_by_a_later_import_is_not_expected(self):
        node = lambda kind, props, children=b"": b"\xfe" + bytes([kind]) + props + children + b"\xff"
        ground = lambda item_id, color: message(1, number(1, item_id) + message(
            3, message(1, b"") + message(30, number(1, color))))
        (self.root / "appearances.dat").write_bytes(ground(100, 24) + ground(101, mapkit.WATER_COLOR))
        paths = []
        for name, item_id in (("a.otbm", 100), ("b.otbm", 101)):
            tile = node(5, bytes([9, 9, 9]) + struct.pack("<H", item_id))
            area = node(4, struct.pack("<HHB", 1000, 2000, 7), tile)
            (self.root / name).write_bytes(b"OTBM" + node(0, b"", node(2, b"", area)))
            paths.append(str(self.root / name))
        self.assertEqual(self.run_validator((3, 4), imports=paths), [])
        self.assertIn("a.otbm only", " ".join(self.run_validator((3, 4), imports=paths[:1])))

    def test_memory_follows_the_tiles_not_the_size_of_the_bounds(self):
        self.assertEqual(self.run_validator((3, 4), (65000, 65000, 7)), [])


if __name__ == "__main__":
    unittest.main()
