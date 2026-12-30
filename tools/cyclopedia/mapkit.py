"""Read-only helpers for the Cyclopedia pack tools: protobuf, catalog, appearances, OTBM and map chunks."""

import collections
import io
import itertools
import json
import lzma
import os
import re
import struct

MINIMAP_TYPE = 2
MINIMAP_SCALE = 0.03125  # one pixel per tile
GROUND_FLOOR = 7
WATER_COLOR = 51
MARK = re.compile(rb"[\xfd\xfe\xff]")  # OTBM escape, node start, node end


def varint(buf, pos):
    result = shift = 0
    while True:
        byte = buf[pos]
        pos += 1
        result |= (byte & 0x7F) << shift
        if not byte & 0x80:
            return result, pos
        shift += 7


def split(buf):
    """[(field number, wire type, raw key and value bytes, value)], enough to rewrite a message."""
    pos = 0
    parts = []
    while pos < len(buf):
        start = pos
        key, pos = varint(buf, pos)
        number, wire = key >> 3, key & 7
        if wire == 0:
            value, pos = varint(buf, pos)
        elif wire == 2:
            length, pos = varint(buf, pos)
            value = buf[pos:pos + length]
            pos += length
        elif wire in (1, 5):
            size = 8 if wire == 1 else 4
            value = buf[pos:pos + size]
            pos += size
        else:
            raise ValueError(f"unsupported wire type {wire}")
        parts.append((number, wire, buf[start:pos], value))
    return parts


def fields(buf):
    return [(number, wire, value) for number, wire, _, value in split(buf)]


# Drawing order of a tile: ground, borders by kind, other items. Keys are the appearance flags clip, bottom and top.
GROUND_LAYER = 0
BORDER_LAYERS = {2: 1, 3: 2, 4: 3}
ITEM_LAYER = 4


def plain_name(name):
    """A file name read from a pack. Assets are flat, so a name with a folder must not be opened or removed."""
    if name in ("", ".", "..") or any(character in name for character in "/\\:"):
        raise SystemExit(f"invalid asset file name: {name!r}")
    return name


def referenced(map_bytes, numbers=(3, 6)):
    """File names referenced by the visual (3) and navigation (6) descriptors."""
    names = set()
    for number, wire, value in fields(map_bytes):
        if number in numbers and wire == 2:
            names.update(plain_name(v.decode()) for n, w, v in fields(value) if n == 3 and w == 2)
    return names


def active_map(assets):
    """(catalog-content.json list, name of the active map-*.dat)."""
    with open(os.path.join(assets, "catalog-content.json"), encoding="utf-8-sig") as handle:
        catalog = json.load(handle)
    names = [entry["file"] for entry in catalog if entry.get("type") == "map"]
    if len(names) != 1:
        raise SystemExit(f"expected one map entry in {assets}, found {len(names)}")
    return catalog, plain_name(names[0])


def map_catalog(path):
    """(visual map asset entries, {4: top left, 5: bottom right}) of a map-*.dat."""
    entries = []
    bounds = {}
    with open(path, "rb") as handle:
        data = handle.read()
    for number, wire, value in fields(data):
        if number in (4, 5) and wire == 2:
            bounds[number] = {n: v for n, _, v in fields(value)}
        if number != 3 or wire != 2:
            continue
        entry = {"type": 0, "x": 0, "y": 0, "z": 0, "file": "", "w": 0, "h": 0, "scale": 0.0}
        for field, _, item in fields(value):
            if field == 1:
                entry["type"] = item
            elif field == 2:
                for axis, _, coordinate in fields(item):
                    entry[{1: "x", 2: "y", 3: "z"}[axis]] = coordinate
            elif field == 3:
                entry["file"] = plain_name(item.decode())
            elif field == 4:
                entry["w"] = item
            elif field == 5:
                entry["h"] = item
            elif field == 7:
                entry["scale"] = struct.unpack("<d", item)[0]
        entries.append(entry)
    return entries, bounds


def world_origin(entry):
    """World position of a chunk: surface minimap stores it directly, everything else is projected."""
    surface_minimap = entry["type"] == MINIMAP_TYPE and entry["z"] <= GROUND_FLOOR
    offset = 0 if surface_minimap else GROUND_FLOOR - entry["z"]
    return entry["x"] - offset, entry["y"] - offset


def count_overlaps(entries, kind):
    """(chunks of this type, pairs that overlap on the same floor and scale)."""
    groups = collections.defaultdict(list)
    for entry in entries:
        if entry["type"] == kind:
            groups[(entry["z"], entry["scale"])].append(entry)
    pairs = sum(1 for group in groups.values() for a, b in itertools.combinations(group, 2)
                if a["x"] < b["x"] + b["w"] and b["x"] < a["x"] + a["w"]
                and a["y"] < b["y"] + b["h"] and b["y"] < a["y"] + a["h"])
    return sum(len(group) for group in groups.values()), pairs


def appearances(path):
    """item id -> {automap color, layer the editor puts the item on}.

    An OTBM item id is the id of its appearance, so no other table is needed.
    """
    result = {}
    with open(path, "rb") as handle:
        data = handle.read()
    for number, wire, value in fields(data):
        if number != 1 or wire != 2:
            continue
        item_id = None
        info = {"automap": 0, "layer": ITEM_LAYER}
        for field, field_wire, item in fields(value):
            if field == 1 and field_wire == 0:
                item_id = item
            elif field == 3 and field_wire == 2:
                for flag, flag_wire, content in fields(item):
                    if flag == 1 and flag_wire == 2:  # bank (ground)
                        info["layer"] = GROUND_LAYER
                    elif flag in BORDER_LAYERS and flag_wire == 0 and content and info["layer"] != GROUND_LAYER:
                        info["layer"] = min(info["layer"], BORDER_LAYERS[flag])
                    elif flag == 30 and flag_wire == 2:
                        for color_field, color_wire, color in fields(content):
                            if color_field == 1 and color_wire == 0:
                                info["automap"] = color
        result[item_id] = info
    return result


def unescape(buf):
    if b"\xfd" not in buf:
        return buf
    out = bytearray()
    index = 0
    while index < len(buf):
        if buf[index] == 0xFD and index + 1 < len(buf):
            out.append(buf[index + 1])
            index += 2
        else:
            out.append(buf[index])
            index += 1
    return bytes(out)


def walk_tiles(data, on_tile):
    """Call on_tile(x, y, z, item ids in stack order) for every tile of an OTBM buffer, one at a time."""
    stack = []  # [node type, properties offset, properties read, value]
    skip = -1
    current = None
    for match in MARK.finditer(data):
        index = match.start()
        if index == skip:
            continue
        byte = data[index]
        if byte == 0xFD:
            skip = index + 1
            continue
        if stack and not stack[-1][2]:
            node = stack[-1]
            node[2] = True
            kind = node[0]
            if kind == 4:  # tile area
                node[3] = struct.unpack_from("<HHB", unescape(data[node[1]:index]), 0)
            elif kind in (5, 14):  # tile, house tile
                area = stack[-2][3]
                if current is not None:
                    on_tile(*current)
                    current = None
                if area is not None:
                    props = unescape(data[node[1]:index])
                    items = []
                    pos = 2 + (4 if kind == 14 else 0)
                    while pos < len(props):
                        attribute = props[pos]
                        pos += 1
                        if attribute == 3:  # tile flags
                            pos += 4
                        elif attribute == 9:  # inline ground
                            items.append(struct.unpack_from("<H", props, pos)[0])
                            pos += 2
                        else:
                            break
                    current = (area[0] + props[0], area[1] + props[1], area[2], items)
                    node[3] = True
            elif kind == 6 and stack[-2][0] in (5, 14) and stack[-2][3]:  # item directly on a tile
                props = unescape(data[node[1]:index])
                if current is not None and len(props) >= 2:
                    current[3].append(struct.unpack_from("<H", props, 0)[0])
        if byte == 0xFE:
            stack.append([data[index + 1], index + 2, False, None])
            skip = index + 1
        elif stack:
            node = stack.pop()
            if node[0] in (5, 14) and current is not None:
                on_tile(*current)
                current = None


def tile_color(ap, items):
    """Color the editor exports: the last one in its drawing order (Tile::addItem, Tile::getMiniMapColor)."""
    color = layer = GROUND_LAYER
    for item_id in items:
        info = ap.get(item_id)
        if not info:
            continue
        if info["layer"] == GROUND_LAYER:
            if layer == GROUND_LAYER:  # a second ground replaces the first one
                color = info["automap"]
        elif info["automap"] and info["layer"] >= layer:
            color, layer = info["automap"], info["layer"]
    return color


def rgb8(color):
    return ((color // 36 % 6) * 51, (color // 6 % 6) * 51, (color % 6) * 51)


def decode_chunk(path):
    """CIP container (header + raw LZMA1) -> RGBA image; plain image files pass through."""
    from PIL import Image

    with open(path, "rb") as handle:
        data = handle.read()
    if not path.endswith(".lzma"):
        return Image.open(io.BytesIO(data)).convert("RGBA")
    pos = 0
    while data[pos] == 0:
        pos += 1
    if data[pos] != 0x70 or data[pos + 1] != 0x0A:
        raise ValueError(f"unknown asset container: {path}")
    pos += 2
    _, pos = varint(data, pos)
    _, pos = varint(data, pos)
    properties = data[pos]
    dictionary = struct.unpack_from("<I", data, pos + 1)[0]
    pos += 13
    remainder = properties // 9
    filters = [{"id": lzma.FILTER_LZMA1, "dict_size": dictionary, "lc": properties % 9,
                "lp": remainder % 5, "pb": remainder // 5}]
    raw = lzma.LZMADecompressor(format=lzma.FORMAT_RAW, filters=filters).decompress(data[pos:])
    return Image.open(io.BytesIO(raw)).convert("RGBA")


def chunk_pixels(assets, entry):
    """Chunk as an array of one pixel per tile (padding cropped, as a client does)."""
    import numpy as np

    image = decode_chunk(os.path.join(assets, entry["file"]))
    image = image.crop((0, 0, min(entry["w"], image.width), min(entry["h"], image.height)))
    return np.asarray(image.resize((entry["w"], entry["h"]), 0))
