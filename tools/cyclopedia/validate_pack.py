"""Check a client map pack against the server maps. Read-only. Needs numpy and Pillow.

Usage: python validate_pack.py <client/assets dir> <server appearances.dat> <main.otbm> [imported.otbm ...]

Fails on: overlapping chunks of one type, floor and scale; a referenced chunk file that is absent; more
than 0.2% of ghost tiles (drawn where the server has nothing or only water) or missing tiles (server floor
that is not drawn) inside the map bounds, which is what shifted or stale chunks produce; or an imported
map drawn under 99% (left out of the export), inside or outside the bounds.
"""

import collections
import mmap
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mapkit  # noqa: E402

FLOORS = 16
BLOCK = 256
ABSENT = 255  # no tile; automap colors stop at 215
# A correct export measured about 0.02% on a 17.9 million tile map; a foreign chunk set 0.6%, a shifted one 2%.
MAX_WRONG_SHARE = 0.002
MIN_IMPORT_COVERAGE = 0.99


def painted_mask(rgba):
    water = mapkit.rgb8(mapkit.WATER_COLOR)
    visible = (rgba[..., 3] > 0) & (rgba[..., :3].sum(axis=-1) > 0)
    return visible & ~((rgba[..., 0] == water[0]) & (rgba[..., 1] == water[1]) & (rgba[..., 2] == water[2]))


def read_tiles(path, on_tile):
    with open(path, "rb") as handle, mmap.mmap(handle.fileno(), 0, access=mmap.ACCESS_READ) as data:
        mapkit.walk_tiles(data, on_tile)


def blocks_of(bounds, left, top, width, height):
    """Yield (block key, slices in the block, slices in a width x height area) for the part inside bounds."""
    x0, y0, x1, y1 = bounds
    ax, ay = max(left, x0), max(top, y0)
    bx, by = min(left + width, x1 + 1), min(top + height, y1 + 1)
    for row in range(ay // BLOCK, (by + BLOCK - 1) // BLOCK):
        for column in range(ax // BLOCK, (bx + BLOCK - 1) // BLOCK):
            cx, cy = max(ax, column * BLOCK), max(ay, row * BLOCK)
            dx, dy = min(bx, (column + 1) * BLOCK), min(by, (row + 1) * BLOCK)
            if cx < dx and cy < dy:
                yield ((column, row),
                       (slice(cy - row * BLOCK, dy - row * BLOCK), slice(cx - column * BLOCK, dx - column * BLOCK)),
                       (slice(cy - top, dy - top), slice(cx - left, dx - left)))


def scan_server(maps, ap, bounds):
    """per floor {block key: automap color or ABSENT} inside the bounds; later maps override earlier ones.

    Blocks are allocated only where tiles exist, so memory follows the map, not the size of the bounds.
    """
    import numpy as np

    x0, y0, x1, y1 = bounds
    floors = [{} for _ in range(FLOORS)]

    def on_tile(x, y, z, items):
        if x0 <= x <= x1 and y0 <= y <= y1 and z < FLOORS:
            key = (x // BLOCK, y // BLOCK)
            block = floors[z].get(key)
            if block is None:
                block = floors[z][key] = np.full((BLOCK, BLOCK), ABSENT, dtype=np.uint8)
            block[y % BLOCK, x % BLOCK] = mapkit.tile_color(ap, items)

    for path in maps:
        read_tiles(path, on_tile)
        print(f"  scanned {os.path.basename(path)}", flush=True)
    return floors


def count_floor(assets, chunks, server, bounds):
    """(colored, ghost, missing) tiles of one floor: the chunks of that floor against its server blocks.

    Chunks are applied in catalog order and a later opaque pixel replaces an earlier one, as a client draws them.
    """
    import numpy as np

    painted = {}
    for entry in chunks:
        if not os.path.isfile(os.path.join(assets, entry["file"])):
            continue
        left, top = mapkit.world_origin(entry)
        pixels = None
        for key, target, source in blocks_of(bounds, left, top, entry["w"], entry["h"]):
            if pixels is None:
                pixels = mapkit.chunk_pixels(assets, entry)
                opaque, mask = pixels[..., 3] > 0, painted_mask(pixels)
            block = painted.get(key)
            if block is None:
                block = painted[key] = np.zeros((BLOCK, BLOCK), dtype=bool)
            visible = opaque[source]
            block[target][visible] = mask[source][visible]

    empty_server = np.full((BLOCK, BLOCK), ABSENT, dtype=np.uint8)
    empty_paint = np.zeros((BLOCK, BLOCK), dtype=bool)
    colored = ghost = missing = 0
    for key in server.keys() | painted.keys():
        color = server.get(key, empty_server)
        drawn = painted.get(key, empty_paint)
        floor_color = (color != ABSENT) & (color != 0) & (color != mapkit.WATER_COLOR)
        colored += int(floor_color.sum())
        ghost += int((drawn & ((color == ABSENT) | (color == mapkit.WATER_COLOR))).sum())
        missing += int((~drawn & floor_color).sum())
    return colored, ghost, missing


def import_coverage(path, ap, assets, minimap, replaced):
    """(colored tiles, colored tiles the pack draws) for one server map, anywhere in the world.

    Tiles in replaced, which a later import owns, are left out; the tiles of this map are added to it.
    """
    import numpy as np

    per_floor = collections.defaultdict(list)
    own = set()

    def on_tile(x, y, z, items):
        own.add((x, y, z))
        if (x, y, z) not in replaced and mapkit.tile_color(ap, items) not in (0, mapkit.WATER_COLOR):
            per_floor[z].append((x, y))

    read_tiles(path, on_tile)
    replaced |= own
    total = drawn = 0
    for z, positions in per_floor.items():
        xs, ys = np.array(positions).T
        painted = np.zeros(len(xs), dtype=bool)
        for entry in minimap:
            if entry["z"] != z or not os.path.isfile(os.path.join(assets, entry["file"])):
                continue
            left, top = mapkit.world_origin(entry)
            inside = (xs >= left) & (xs < left + entry["w"]) & (ys >= top) & (ys < top + entry["h"])
            if inside.any():
                pixels = mapkit.chunk_pixels(assets, entry)
                painted[inside] |= painted_mask(pixels[ys[inside] - top, xs[inside] - left])
        total += len(xs)
        drawn += int(painted.sum())
    return total, drawn


def validate(assets, appearances_path, maps):
    """Print the report and return the list of failures (empty means the pack is good)."""
    failures = []
    map_file = os.path.join(assets, mapkit.active_map(assets)[1])
    entries, raw_bounds = mapkit.map_catalog(map_file)
    top_left, bottom_right = raw_bounds[4], raw_bounds[5]
    bounds = (top_left.get(1, 0), top_left.get(2, 0), bottom_right.get(1, 0), bottom_right.get(2, 0))
    print(f"map bounds {bounds}")
    for kind, label in ((mapkit.MINIMAP_TYPE, "MINIMAP"), (1, "SATELLITE")):
        chunks, pairs = mapkit.count_overlaps(entries, kind)
        print(f"{label}: {chunks} chunks, overlapping pairs = {pairs}")
        if pairs:
            failures.append(f"{label}: {pairs} overlapping chunk pairs")
    with open(map_file, "rb") as handle:
        names = mapkit.referenced(handle.read())
    absent = [name for name in names if not os.path.isfile(os.path.join(assets, name))]
    if absent:
        failures.append(f"{len(absent)} chunk files referenced by the map are absent")

    ap = mapkit.appearances(appearances_path)
    server = scan_server(maps, ap, bounds)
    minimap = [e for e in entries
               if e["type"] == mapkit.MINIMAP_TYPE and abs(e["scale"] - mapkit.MINIMAP_SCALE) < 1e-9]
    colored = ghost = missing = 0
    for z in range(FLOORS):
        counts = count_floor(assets, [e for e in minimap if e["z"] == z], server[z], bounds)
        colored, ghost, missing = colored + counts[0], ghost + counts[1], missing + counts[2]
    total = max(colored, 1)
    print(f"inside the bounds: {total} colored tiles, ghost = {ghost}, missing = {missing}")
    for name, value in (("ghost", ghost), ("missing", missing)):
        if value > total * MAX_WRONG_SHARE:
            failures.append(f"{value} {name} tiles ({value / total:.1%})")

    replaced = set()
    for path in reversed(maps[1:]):  # the last import wins
        count, drawn = import_coverage(path, ap, assets, minimap, replaced)
        share = drawn / count if count else 1.0
        print(f"imported {os.path.basename(path)}: {drawn} of {count} colored tiles drawn ({share:.2%})")
        if share < MIN_IMPORT_COVERAGE:
            failures.append(f"{os.path.basename(path)} only {share:.1%} drawn: was it imported?")
    return failures


if __name__ == "__main__":
    problems = validate(sys.argv[1], sys.argv[2], sys.argv[3:])
    print("RESULT: " + ("FAIL - " + "; ".join(problems) if problems else "OK"))
    sys.exit(1 if problems else 0)
