"""Regenerate the client minimap and satellite from server maps in one command. Never publishes anything.

Usage:
  python export_map_pack.py --editor <RME executable> --main-map <world/main.otbm> --appearances <appearances.dat>
      --published <client folder served today, with assets/> --out <new folder> [--import-dir <folder>]

Steps: copy the published client folder; run the editor export on the main map, importing EVERY .otbm of
the import folder (default: "custom" next to the main map) in name order; finalize (see finalize_pack.py);
validate against the same maps (see validate_pack.py); write <out>/<out name>.zip. Exit code 0 only when
everything passed. Needs Python 3, numpy and Pillow. A large world needs several GB of free memory.
"""

import argparse
import glob
import hashlib
import json
import os
import shutil
import subprocess
import sys
import zipfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import finalize_pack  # noqa: E402
import validate_pack  # noqa: E402

EDITOR_ERRORS = {2: "client assets did not load", 3: "main map did not load", 4: "a map did not import",
                 5: "the export failed"}
EDITOR_TIMEOUT_SECONDS = 3600


def parse_arguments(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--editor", help="editor executable with --export-cyclopedia (unused with --skip-export)")
    parser.add_argument("--main-map", required=True, help="main .otbm of the server")
    parser.add_argument("--import-dir", help='maps to import on top of it (default: "custom" next to the main map)')
    parser.add_argument("--appearances", required=True, help="appearances.dat used by the server")
    parser.add_argument("--published", required=True, help="client folder served to players today")
    parser.add_argument("--out", required=True, help="new work folder")
    parser.add_argument("--assets-version", default="15.32", help="client version written for the editor")
    parser.add_argument("--drop-navigation", action="store_true", help="do not ship navigation assets")
    parser.add_argument("--editor-bounds", action="store_true", help="keep the editor bounds, not the published ones")
    parser.add_argument("--skip-export", action="store_true", help="reuse the export already in <out>/client")
    parser.add_argument("--dry-run", action="store_true", help="show the maps and the editor command only")
    return parser.parse_args(argv)


def imported_maps(main_map, import_dir):
    folder = import_dir or os.path.join(os.path.dirname(main_map), "custom")
    if import_dir and not os.path.isdir(folder):
        raise SystemExit(f"import folder not found: {folder}")
    return sorted(glob.glob(os.path.join(glob.escape(folder), "*.otbm")))


def inside(path, folder):
    path, folder = (os.path.normcase(os.path.realpath(p)) for p in (path, folder))
    return path == folder or path.startswith(os.path.join(folder, ""))


def editor_command(editor, client, main_map, imports):
    command = [editor, "--export-cyclopedia", os.path.join(client, "assets"), main_map, "--assets", client]
    for path in imports:
        command += ["--import", path]
    return command


def run_editor(editor, client, main_map, imports, version, log_path):
    package = os.path.join(client, "package.json")
    if not os.path.isfile(package):
        with open(package, "w", encoding="utf-8") as handle:
            json.dump({"version": version}, handle)
    catalog = os.path.join(client, "assets", "catalog-content.json")
    # A known old time, so any write by the editor changes it even with coarse timestamps
    os.utime(catalog, ns=(0, 0))
    before = os.stat(catalog).st_mtime_ns
    with open(log_path, "w") as log:
        try:
            code = subprocess.run(editor_command(editor, client, main_map, imports), stdout=log,
                                  stderr=subprocess.STDOUT, timeout=EDITOR_TIMEOUT_SECONDS).returncode
        except subprocess.TimeoutExpired:
            raise SystemExit(f"editor did not finish; does it support --export-cyclopedia? log: {log_path}")
    if code:
        raise SystemExit(f"editor exit code {code} ({EDITOR_ERRORS.get(code, 'unknown')}); log: {log_path}")
    if os.stat(catalog).st_mtime_ns == before:
        raise SystemExit(f"editor ended without writing a new map; log: {log_path}")


def pack(out, client):
    target = os.path.join(out, os.path.basename(out) + ".zip")
    count = 0
    with zipfile.ZipFile(target, "w", zipfile.ZIP_DEFLATED) as archive:
        for root, directories, files in os.walk(client):
            directories.sort()
            for name in sorted(files):
                path = os.path.join(root, name)
                archive.write(path, "client/" + os.path.relpath(path, client).replace(os.sep, "/"))
                count += 1
    print(f"ZIP {target}\n  {count} files, {os.path.getsize(target)} bytes, sha256 {finalize_pack.digest(target)}")


def main(argv=None):
    args = parse_arguments(argv)
    main_map, appearances, published, out = (
        os.path.abspath(p) for p in (args.main_map, args.appearances, args.published, args.out))
    client = os.path.join(out, "client")
    if inside(out, published):
        raise SystemExit(f"--out must be outside the published client folder: {out}")
    for path in (main_map, appearances, os.path.join(published, "assets", "catalog-content.json")):
        if not os.path.isfile(path):
            raise SystemExit(f"not found: {path}")
    imports = imported_maps(main_map, args.import_dir and os.path.abspath(args.import_dir))
    print(f"main map: {main_map}")
    print(f"imported maps ({len(imports)}): {', '.join(os.path.basename(p) for p in imports) or 'none'}")

    if not args.skip_export:
        if not args.editor or not os.path.isfile(args.editor):
            raise SystemExit("--editor must point to the editor executable")
        editor = os.path.abspath(args.editor)
        if args.dry_run:
            print(subprocess.list2cmdline(editor_command(editor, client, main_map, imports)))
            return 0
        if os.path.exists(out) and os.listdir(out):
            raise SystemExit(f"--out must be new or empty: {out}")
        shutil.copytree(published, client, ignore=shutil.ignore_patterns("bkps"))
        run_editor(editor, client, main_map, imports, args.assets_version, os.path.join(out, "export.log"))
    elif args.dry_run:
        return 0

    problems = finalize_pack.finalize(client, published, args.drop_navigation, args.editor_bounds)
    problems += validate_pack.validate(os.path.join(client, "assets"), appearances, [main_map] + imports)
    if problems:
        print("RESULT: FAIL - " + "; ".join(problems) + "\nDo not publish this pack.")
        return 1
    pack(out, client)
    print("RESULT: OK. Publish it as a complete asset set: merging it over older map entries makes them overlap.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
