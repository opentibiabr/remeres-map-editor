"""Finalize an editor export made over a copy of a published client folder. Writes only in the export.

Usage: python finalize_pack.py <export client dir> <published client dir> [--drop-navigation] [--editor-bounds]

- keeps the published map bounds, so the client view limits do not change (--editor-bounds keeps the
  bounds the editor computed);
- with --drop-navigation, removes the optional navigation descriptors and files;
- renames map-<sha256>.dat, points catalog-content.json at it, removes bkps/ and an added package.json;
- checks that every referenced file exists and that nothing except map data differs from the published folder.
"""

import argparse
import hashlib
import json
import os
import shutil
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mapkit  # noqa: E402

MAP_DATA_PREFIXES = ("minimap-", "satellite-", "navigation-", "map-")


def digest(path):
    value = hashlib.sha256()
    with open(path, "rb") as handle:
        for block in iter(lambda: handle.read(1 << 20), b""):
            value.update(block)
    return value.hexdigest()


def listing(folder):
    """Relative paths of every file of a client folder, ignoring export backups."""
    result = set()
    for root, directories, files in os.walk(folder):
        directories[:] = [d for d in directories if d != "bkps"]
        result.update(os.path.relpath(os.path.join(root, name), folder) for name in files)
    return result


def is_map_data(path):
    """Whether a path relative to the client folder may differ from the published one."""
    folder, name = os.path.split(path)
    return folder == "assets" and (name.startswith(MAP_DATA_PREFIXES) or name == "catalog-content.json")


def other_entries(catalog):
    """Catalog entries that are not the map, in a form that ignores formatting and order."""
    return sorted(json.dumps(entry, sort_keys=True) for entry in catalog if entry.get("type") != "map")


def finalize(export_client, published_client, drop_navigation=False, editor_bounds=False):
    """Rewrite the export and return the list of failures."""
    export_assets = os.path.join(export_client, "assets")
    published_assets = os.path.join(published_client, "assets")
    if os.path.realpath(export_assets) == os.path.realpath(published_assets):
        raise SystemExit("export and published folders must differ")
    catalog, new_name = mapkit.active_map(export_assets)
    published_catalog, old_name = mapkit.active_map(published_assets)
    with open(os.path.join(export_assets, new_name), "rb") as handle:
        new = handle.read()
    with open(os.path.join(published_assets, old_name), "rb") as handle:
        old = handle.read()
    bounds = {} if editor_bounds else {n: raw for n, _, raw, _ in mapkit.split(old) if n in (4, 5)}

    out = b"".join(bounds.get(number, raw) for number, _, raw, _ in mapkit.split(new)
                   if not (drop_navigation and number == 6))
    name = f"map-{hashlib.sha256(out).hexdigest()}.dat"
    with open(os.path.join(export_assets, name), "wb") as handle:
        handle.write(out)
    for entry in catalog:
        if entry.get("type") == "map":
            entry["file"] = name
    with open(os.path.join(export_assets, "catalog-content.json"), "w", encoding="utf-8") as handle:
        json.dump(catalog, handle, indent=2)
    if new_name != name:
        os.remove(os.path.join(export_assets, new_name))
    dropped = mapkit.referenced(new, (6,)) - mapkit.referenced(out) if drop_navigation else set()
    for file_name in dropped:
        path = os.path.join(export_assets, file_name)
        if os.path.isfile(path):
            os.remove(path)
    shutil.rmtree(os.path.join(export_assets, "bkps"), ignore_errors=True)
    added_package = os.path.join(export_client, "package.json")
    if os.path.isfile(added_package) and not os.path.isfile(os.path.join(published_client, "package.json")):
        os.remove(added_package)

    missing = [f for f in mapkit.referenced(out) if not os.path.isfile(os.path.join(export_assets, f))]
    before, after = listing(published_client), listing(export_client)
    different = (before ^ after) | {
        f for f in before & after
        if digest(os.path.join(published_client, f)) != digest(os.path.join(export_client, f))
    }
    unexpected = sorted(f for f in different if not is_map_data(f))
    print(f"map data -> {name}; navigation files dropped: {len(dropped)}")
    print(f"files different from the published folder: {len(different)}; outside map data: {unexpected[:10]}")
    failures = []
    if missing:
        failures.append(f"{len(missing)} referenced map files are missing")
    if unexpected:
        failures.append(f"files that are not map data changed: {unexpected[:10]}")
    if other_entries(catalog) != other_entries(published_catalog):
        failures.append("catalog entries that are not the map changed")
    return failures


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("export_client")
    parser.add_argument("published_client")
    parser.add_argument("--drop-navigation", action="store_true")
    parser.add_argument("--editor-bounds", action="store_true")
    args = parser.parse_args()
    problems = finalize(args.export_client, args.published_client, args.drop_navigation, args.editor_bounds)
    print("RESULT: " + ("FAIL - " + "; ".join(problems) if problems else "OK"))
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
