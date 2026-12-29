# Commands before opening and after saving a map

The editor can run a program before it opens a map and another one after it saves it. Use this when the map file is not the only copy of the map: a script can create it from another format, copy it to a server, or keep a record of every save.

The fields are in Preferences > Editor > Commands:

| Field | When it runs |
| --- | --- |
| Before opening | Before the map file is read. When the program fails, the editor shows what it printed and asks whether to open the map as it is. |
| After saving | After the map, the creatures, the houses and the zones are written, also with Save As. When it fails, the editor says so; the map is saved either way. |
| Only for maps | The commands run only when the full path of the map matches. `*` stands for any text and `?` for one character; both `/` and `\` work. The default is every map. |

An empty command runs nothing, which is the default.

- Write the program as a name that is in the PATH or as a full path. It runs in the folder of the map, so relative paths in its arguments start there.
- `{map}` is replaced by the full path of the map.
- The program starts directly and not through a shell. For pipes or `%VARIABLES%`, call the shell yourself: `cmd /c ...` or `sh -c '...'`. `{map}` is already quoted, so pass it to `sh` as an argument instead of inside the script: `sh -c 'python ../tools/make_map.py "$1"' sh {map}`.
- An exit code other than 0 means that it failed.
- The editor waits for the program, so it has to finish by itself and cannot ask questions.
- The command-line exports also run the program before they open the map. When it fails, the export stops with an error instead of asking.

Examples:

```text
python ../tools/make_map.py {map}
cmd /c copy /y {map} D:\server\world
```

## Command Output

What the program prints after a save is shown in the Command Output window. Click on a line with a position, such as `32369,32241,7`, to go there; for a row of tiles, `32369-32375,32241,7`, it goes to the first one. The window shows the first 2,000 lines, and Export writes them to a file.

## Maps from other people

The commands are in the settings of the editor and never come from a map. A script with a relative path is the one next to that map, though. If you open maps from people you do not know, use an absolute path or limit the commands to your own folders with Only for maps.
