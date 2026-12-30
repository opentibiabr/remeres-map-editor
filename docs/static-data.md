# Cyclopedia Static and Map Data Export

This document explains how this RME fork exports Cyclopedia house data, map data, minimap assets, and satellite assets.

For follow-up performance work that intentionally stays outside the compatibility contract, see [cyclopedia-export-roadmap.md](cyclopedia-export-roadmap.md).

Scope:

- `staticdata-<sha256>.dat`
- `staticmapdata-<sha256>.dat`
- `map-<sha256>.dat`
- `minimap-<scale>-<chunk_x>-<chunk_y>-<floor>-<sha256>.bmp.lzma`
- `satellite-<scale>-<chunk_x>-<chunk_y>-<floor>-<sha256>.bmp.lzma`
- `navigation-32-<chunk_x>-<chunk_y>-<floor>-<sha256>.bmp.lzma`
- integration through `catalog-content.json`

Main code references:

- `source/protobuf/staticdata.proto`
- `source/protobuf/staticmapdata.proto`
- `source/protobuf/mapdata.proto`
- `source/iomap_otbm.cpp`
  - `IOMapOTBM::saveStaticData(...)`
  - `IOMapOTBM::saveCyclopediaMapData(...)`
  - `IOMapOTBM::serializeCyclopediaMapData(...)`
  - `mergeStaticDataTemplate(...)`
  - `buildStaticMapHouseTemplate(...)`
  - `buildStaticMapHousePreviewData(...)`
  - `buildStaticMapHouseTemplates(...)`

## 1. Overview

The Cyclopedia export is split into two user-facing flows:

1. Static house export writes `staticdata` and `staticmapdata`.
2. Cyclopedia map export writes `mapdata` and its referenced minimap/satellite assets.

In the client, Cyclopedia combines:

- static house data (`staticdata` + `staticmapdata`)
- map data and map assets (`mapdata` + `minimap`/`satellite`)
- dynamic state from the server, such as house auctions, status, and bids

## 2. Files and Catalog

Data files are written under the selected assets directory and referenced by `catalog-content.json`.

Catalog entries managed by the exporter:

- `type: "staticdata"` points to `staticdata-<sha256>.dat`.
- `type: "staticmapdata"` points to `staticmapdata-<sha256>.dat`.
- `type: "map"` points to `map-<sha256>.dat`.

Minimap, satellite, and navigation files are not listed directly in `catalog-content.json`. Visual files are referenced by `MapData.mapassets` inside `map-<sha256>.dat`; the optional `MapData.navigationassets` field references static path geometry.

Important rules:

- the hash in every hash-named data filename must match the file content.
- template files are rejected when their filename hash does not match their content.
- the default template lookup names are `staticdata.dat`, `staticmapdata.dat`, and `map.dat`, but final written files use hash-named filenames.
- existing replaced files are moved to a timestamped snapshot under `bkps` before the new file is written.
- backup snapshots are never overwritten; if two exports happen in the same second, a numeric suffix is added to the snapshot directory.
- when `mapdata` is replaced, the previous `mapdata` file and its referenced minimap/satellite/navigation assets are moved to the export snapshot.
- template `SUBAREA` assets are preserved in place because merged `mapdata` keeps referencing them.
- if a preserved `SUBAREA` asset is missing from the output assets directory, the exporter restores it from the newest matching backup snapshot or from the source client assets before writing the new `mapdata`.
- before updating `catalog-content.json`, every asset referenced by the final `mapdata` must exist in the output assets directory.

## 3. Protobuf Structure

## 3.1 staticdata

Contains per-house metadata:

- house id
- name
- city
- rent
- beds
- square meters
- flags
- anchor position

Primary uses:

- filling the Cyclopedia house list
- resolving static metadata by `houseId`
- serving as the base for id remapping during template merge

## 3.2 staticmapdata

Legacy CIP-compatible house preview format:

- `house_id`
- `data.origin (pos_x, pos_y, pos_z)`
- `data.dimensions (pos_x=width, pos_y=height, pos_z=floors)`
- `data.preview.layer.tile[]`
  - `item[].value` (item client ids)
  - `skip`

## 3.3 mapdata

Map data contains Cyclopedia map bounds and asset descriptors:

- `topleftedge`
- `bottomrightedge`
- `mapassets[]`
  - `type` (`SUBAREA`, `MINIMAP`, or `SATELLITE`)
  - `topleft`
  - `filename`
  - `widthsquare`
  - `heightsquare`
  - `scale`

The exporter scans floors `0..15`, including underground floors, and emits minimap and satellite chunks only for floors and chunks that contain visible tile data. The upper floor limit follows `rme::MapMaxLayer`; empty floors do not create assets. `SUBAREA` entries come from the template mapdata and are kept for client compatibility.

Current emitted scales:

- `1/64` with `1024` square chunks and `0.5` pixels per square.
- `1/32` with `512` square chunks and `1.0` pixel per square.
- `1/16` with `256` square chunks and `2.0` pixels per square.

The same scale set is emitted for both minimap and satellite assets.

### Optional navigation extension

`MapData.navigationassets` is repeated protobuf field `6`. Each descriptor reuses `MapAssets`, with wire type `MINIMAP`, scale `1/32`, and a bitmap whose width and height equal `widthsquare` and `heightsquare`. Dimensions are positive and at most `512` squares per axis. Older readers can ignore field `6`; the existing visual `mapassets` field `3` and its enum values are unchanged. Navigation files are data only and must not be rendered as map textures.

The payload uses the same CIP LZMA container and 32-bit BMP encoder as visual assets, with exactly one pixel per tile and these logical RGBA channels:

| Channel | Value |
| --- | --- |
| R | Geometry flags: `NotPathable = 2`, `NotWalkable = 4`, `Empty = 8`; combined with bitwise OR. No exploration bit is exported. |
| G | Ground speed in units of ten: `ceil(speed / 10)`, clamped to `1..255`. Missing ground uses `10`. |
| B | Original 8-bit minimap palette index. A missing tile uses `255`. |
| A | `255`. |

Missing tiles or missing ground are `NotWalkable | Empty`. For tiles with ground, both ground and static items contribute their real `unpassable` and `blockPathfinder` properties to `NotWalkable` and `NotPathable`. Color never decides passage: equal minimap colors may represent a walkable floor or an obstacle. Dynamic server state can still change passage after export and must override this static geometry in a consumer.

Navigation covers occupied chunks on floors `0..15`, including cells with zero minimap color. It reuses the existing sparse `512`-square plan and bounded asset encoder queue, with no image resampling or additional whole-map planning scan. Navigation encoding failures reject the export rather than publishing a partial geometry layer. The exporter replaces template navigation with current-map geometry, preserves template `SUBAREA` visuals, and includes navigation in backup, restore, and final referenced-file validation. Consumers should not infer exploration from static geometry; their personal discovery state remains separate.

### Map asset origin projection

Generated `MINIMAP` descriptors of the surface floors (`0..7`) store the world position of the chunk, as the CipSoft client assets do: `topleft.posx = worldChunkStartX`, `topleft.posy = worldChunkStartY`.

`SATELLITE`, underground `MINIMAP` (floors `8..15`), and navigation descriptors store their `topleft` coordinates in the ground-floor projection:

- `floorOffset = 7 - floor`
- `topleft.posx = worldChunkStartX + floorOffset`
- `topleft.posy = worldChunkStartY + floorOffset`
- `topleft.posz = floor`

The client recovers the bitmap's world origin by subtracting `7 - floor` from both coordinates. For example, a chunk starting at world `(100, 100)` stores `(99, 99, 8)` on floor `8` and `(92, 92, 15)` on floor `15`. Bitmap sampling, global map bounds, and chunk filenames retain world coordinates. Template `SUBAREA` descriptors are preserved as supplied.

Projected origins must remain within the client's unsigned 16-bit coordinate range `0..65535`. An origin outside that range rejects the export during planning with a diagnostic, before rendering or encoding chunks and before replacing assets or catalog entries. Clamping the origin would move the bitmap relative to its tiles. For example, world coordinate `0` on floor `8` is rejected because its projected origin is `-1`; coordinate `8` on floor `15` projects to `0` and is valid. Normal RME map coordinates are limited to `65000`, below the upper projection boundary.

## 4. CIP Serialization Semantics

`staticmapdata` tiles are serialized linearly inside a `width * height * floors` volume.

Decoding:

1. `linearIndex` starts at `0`.
2. each serialized entry represents the current cell.
3. next index is `linearIndex = linearIndex + skip + 1`.

Index-to-local-coordinate mapping:

- `floorArea = width * height`
- `floor = linearIndex / floorArea`
- `planeIndex = linearIndex % floorArea`
- `x = planeIndex / height`
- `y = planeIndex % height`

Absolute world coordinate:

- `worldX = origin.x + x`
- `worldY = origin.y + y`
- `worldZ = origin.z + floor`

## 5. Current RME Export Flow

Static house export:

1. load `staticdata` and `staticmapdata` templates when they are available.
2. serialize current map house data.
3. merge generated `staticdata` with the template only when at least one current-map house matches it.
4. build house preview templates from template `staticmapdata` only for compatible template exports.
5. export each house preview while preserving template framing when available, otherwise use dynamic map framing.
6. write hash-named final files and update `catalog-content.json`.

The same export runs without the GUI dialogs from the command line, which is useful for scripted checks and CI:

```
RME --export-static-houses <output dir> [--houses "Name A,Name B"] <map.otbm>
```

- `<output dir>` is the client assets folder (or any folder) that receives the files, exactly like the folder picked in the menu.
- `--houses` limits the export to the listed house names, separated by comma or semicolon; without it every house is exported.
- The editor loads the map, exports, logs the report (counts, file names, failed houses, errors) and exits without showing its window or saving settings.
- Exit code: `0` success, `3` exported with warnings (failed house previews or reported errors), `1` map could not be opened or the export failed (for example a `--houses` filter that matches no house), and a non-zero code without opening the editor for invalid arguments.
- CIP `staticdata`/`staticmapdata` templates are looked up in the output folder and in the configured client assets folder. When neither has a valid template, the export reports the "No valid staticdata template" warning and exits with `3`.
- No dialog waits for an answer: messages and lists the editor would show are written to the log, and questions are answered "No" (so the missing-creatures search and crash recovery are skipped). Invalid options, options of the other export, an option without a value, and an empty `--houses` stop before the map loads.

Cyclopedia map export:

1. load the existing `map` template when available.
2. scan map bounds across floors `0..15`, including underground tile data.
3. render minimap chunks from tile minimap colors.
4. render satellite chunks for Surface View from the actual tile sprite stack, with minimap colors used only as fallback terrain.
5. write each chunk as BMP bytes inside the CIP LZMA asset container.
   The `1/32` jobs also encode exact static navigation cells into the separate optional field `6`; visual RGB chunks retain their original contents.
6. merge compatible template `mapdata` fields.
7. write hash-named `map-<sha256>.dat`, write referenced assets, and update `catalog-content.json`.

The same export runs from the command line, without showing a window or a dialog:

```
RME --export-cyclopedia <assets dir> [--assets <client dir>] [--import <map.otbm>]... <map.otbm>
```

- `--assets` is the client folder the editor loads instead of the configured one.
- `--import` merges another map before the export. It can be repeated; a later map replaces the tiles of an earlier one.
- Messages go to the log, questions are answered "Yes" (for example, growing the map to fit an import), and no setting is saved.
- Exit code: `0` exported, `2` client assets not loaded, `3` main map not loaded or its [command before opening](map-commands.md) failed, `4` a map was not imported, `5` export failed.

Existing exports limited to floors `0..7` must be regenerated to provide underground minimap and satellite layers. The exporter supplies the same floor and chunk coordinates for both asset types; discovery and darkening are client rendering behavior.

Compatibility details currently applied:

- no per-tile house/context mask is serialized in the compatibility export.
- when a valid house template is present, template framing (`origin/dimensions/skip`) is preserved.
- template item payload can be preserved to keep visual parity with the CIP client.
- dynamic fallback is used for custom maps or houses without a matching template entry.
- minimap sea/background pixels use the Cip minimap water color `(51, 102, 153)`.
- minimap downscaling uses weighted averaging to avoid checker/pixel aliasing.
- minimap upscaling stays nearest-neighbor to keep tile-aligned pixels.
- Surface View must be emitted as `SATELLITE` assets; minimap colors are only used as a fallback behind sprite pixels.
- Surface View draws the ground, border, and item sprites in tile draw order so the exported map stays close to CipSoft's surface view.
- Surface View sprites are composed on a transparent intermediate image; satellite sea color is only applied to pixels that remain empty on the ground layer.
- downscaling preserves alpha during sampling, then exported Surface View pixels that contain sprite data are resolved as opaque so the client does not tint them with the sea/background color.

## 6. How the Client Receives and Renders

Logical flow:

1. client loads `staticdata`, `staticmapdata`, and `map` from assets.
2. `mapdata` points the client to minimap and satellite chunk filenames.
3. server sends dynamic house list/state using house ids.
4. client matches dynamic `houseId` with static metadata/preview.
5. house preview is decoded via `origin + dimensions + tile/skip/item`.
6. map chunks are rendered from `MapData.mapassets` using `topleft`, `widthsquare`, `heightsquare`, and `scale`; `MINIMAP` feeds Map View and `SATELLITE` feeds Surface View.
7. external house context (`outside`/blur background) is rendered in a separate pass, aligned to the same preview frame.

Key point:

- outside blur/context depends on correct house framing.
- if `origin/dimensions` diverge from the expected CIP frame, context appears stretched, shifted, or out-of-scale.
- if minimap chunks are downscaled by nearest-neighbor sampling, large areas can look checker-patterned or overly pixelated.

## 7. Typical Visual Regression Causes

House preview symptom:

- house tiles look mostly correct, but outside blur/context has wrong scale/alignment.

Typical causes:

- exported `staticmapdata` has `origin/dimensions` different from the CIP template.
- template file was loaded from a hash-mismatched asset.

Map asset symptom:

- exported minimap appears checker-patterned or too pixelated.

Typical causes:

- downscaled minimap chunks used point sampling instead of averaging.
- the `1/16` layer was not emitted, forcing the client to magnify a lower-resolution layer.

Current exporter protections:

- validates embedded hash in data filenames.
- rejects invalid templates.
- tries a hash-valid sibling template when available.
- falls back to current-map dynamic export when no compatible template is found.
- skips out-of-bounds map coordinates before tile lookup so preview and map asset scans cannot alias negative coordinates into high map regions.
- ignores tiles whose minimap color is `0` so they do not overwrite the chunk background with black pixels.
- writes filenames whose embedded hash matches the generated content.
- emits `1/64`, `1/32`, and `1/16` minimap/satellite layers.
- stores backups in timestamped `bkps/export-*` snapshots instead of replacing an existing `.bkp` file.
- provides a `File > Client Assets > Restore Client Assets Backup` menu action that restores a selected snapshot and first moves overwritten current files into a `bkps/restore-*` safety snapshot.
- uses `GameSprite::getSpriteID(...)` for exported sprite image lookup; `GameSprite::getHardwareID(...)` is a GL texture/atlas id and must not be serialized or used as an asset sprite id.
- preserves full-size sprite images for export sampling so multi-tile sprites can be sampled with draw offsets instead of being cropped to one tile.

## 8. Validation Checklist

A non-build source-contract check can be run from the repository root:

```sh
python scripts/tests/cyclopedia_floor_contract_test.py
python scripts/tests/cyclopedia_origin_contract_test.py
python scripts/tests/cyclopedia_navigation_contract_test.py
python scripts/tests/cyclopedia_pack_tools_test.py
```

`cyclopedia_pack_tools_test.py` runs the tools of section 11 on synthetic data.

These check the floor range, shared planning and bounds, sparse floor jobs, paired asset scales and floor metadata, and the origin projection round trip and coordinate boundaries. The origin check interprets constrained arithmetic extracted from the source and checks serializer wiring. Neither check compiles C++, validates rendered images, or executes an export.

The navigation check verifies protobuf field separation, bounded medium-scale planning, real collision-property wiring, source-extracted speed arithmetic, channel defaults, template replacement, and backup/restore participation. It does not execute the C++ tile builder or encode an asset. A compiled exporter and a compatible client are still needed for integrated validation.

1. verify final data file hashes.

```sh
sha256sum assets/staticmapdata-<hash>.dat
sha256sum assets/staticdata-<hash>.dat
sha256sum assets/map-<hash>.dat
```

2. computed hash must match `<hash>` in each data filename.

3. verify `catalog-content.json` references the current `staticdata`, `staticmapdata`, and `map` files.

4. inspect `map-<hash>.dat` and verify each `MapData.mapassets[].filename` exists under the assets directory.

5. validate reference houses in client:

- `40503`
- `40211`
- `40510`
- `10301`
- `10302`

6. if house preview mismatch appears, compare:

- `origin`
- `dimensions`
- serialized tile count
- `skip` progression semantics

7. if map image mismatch appears, compare:

- emitted scale list
- `topleft`
- `widthsquare`
- `heightsquare`
- generated chunk filename
- BMP dimensions after LZMA decode

8. on a map with underground tiles, verify that floor `8` and the deepest occupied floor have `MINIMAP` and `SATELLITE` descriptors at all three scales. Confirm that floors without tile data have no generated chunks, that underground coordinates are included in map bounds, and that existing template `SUBAREA` assets remain referenced.

9. verify every `navigationassets` filename exists and its decoded BMP has exactly the descriptor's tile dimensions. Compare equal-color walkable and blocked tiles against the source item properties, check void/groundless cells, and confirm that navigation produces a route before visiting without revealing the HD map. Regenerate geometry from the map and item definitions used by the server; visual similarity alone cannot establish collision parity.

## 9. Regression Prevention Rules

1. use hash-valid CIP templates for original CIP-compatible maps.
2. do not reintroduce per-tile house/context mask serialization in the compatibility path.
3. do not shift template framing during merge/remap.
4. keep linear decode semantics (`+ skip + 1`).
5. keep custom-map exports independent from unmatched CIP templates.
6. keep minimap and satellite `mapassets` metadata aligned with the generated chunk dimensions.
7. keep the `1/16` layer when changing map asset generation.
8. keep Surface View sprite-based: draw ground, borders, and items into `SATELLITE` assets in tile draw order, using minimap colors only as fallback terrain.
9. do not use GL texture/atlas ids as exported sprite ids; use `GameSprite::getSpriteID(...)`.
10. validate changes on a real CIP-compatible client after exporter modifications.

## 10. Summary

Cyclopedia quality depends on:

1. correct static files (`staticdata` + `staticmapdata`).
2. correct map files (`mapdata` + referenced minimap/satellite assets).
3. CIP-preserving house framing (`origin/dimensions/skip`) so house and outside context share the same projection space.
4. complete, correctly scaled map asset layers so the client does not over-magnify a lower-resolution chunk.

When export preserves this contract, house geometry, outside blur/context, minimap, and satellite chunks align with expected CIP behavior.

## 11. Server Map Pack

`tools/cyclopedia/export_map_pack.py` regenerates the minimap and satellite a client receives for a server world. It needs Python 3 with `numpy` and `Pillow`, an editor build with `--export-cyclopedia`, and the client folder (the one holding `assets/`) that players are served today.

```sh
python tools/cyclopedia/export_map_pack.py --editor <editor executable> --main-map <world/main.otbm> --appearances <appearances.dat> --published <client folder> --out <new folder>
```

Add `--dry-run` to see which maps are imported and the editor command. The tool:

1. copies the published client folder and runs the batch export on the main map, importing every `.otbm` of `custom/` next to it (or of `--import-dir`) in name order, so a new map needs no change in the command;
2. keeps the published map bounds (`--editor-bounds` keeps the computed ones) and, with `--drop-navigation`, removes the navigation extension;
3. checks that nothing except map data differs from the published folder;
4. validates the result against the same maps: no overlapping chunks, every referenced file present, at most 0.2% ghost or missing tiles inside the bounds, and every imported map drawn on at least 99% of its colored tiles;
5. writes a ZIP of the client folder. It never publishes.

Maps the server loads only at runtime (quests, events, world changes) are not part of the export. Ship the result as a complete asset set: merging its map data over older entries makes chunks overlap, and clients draw both.

`validate_pack.py <client/assets> <appearances.dat> <main.otbm> [imported.otbm ...]` checks any existing pack the same way.
