# dctool

`dctool` is a small C++17 command-line toolkit for Sega Dreamcast disc images.
It was extracted from the Dreamcast tooling in
[`M5Devs/OpenROM`](https://github.com/M5Devs/OpenROM) so the editor, inspector,
and patch builder can be used without the GUI.

The `.dcp` implementation is compatible with **Universal Dreamcast Patcher
(UDP) v2.1.7**. A `.dcp` is a ZIP container holding any of:

- `bootsector/IP.BIN` — a replacement boot sector;
- ordinary relative paths — whole replacement files;
- `xdelta/<relative path>.xdelta` — xdelta3 deltas against the source disc.

That is the same layout OpenROM has produced and applied since its DCP patch
builder shipped in v3.7.0.

## Commands

```text
dctool ipbin read <IP.BIN>
dctool ipbin write <in> <out> [--product-name ...] [--region-free] [--vga=on]
dctool gdi info <game.gdi> [--output tracks.json]
dctool gdi extract-ipbin <game.gdi> <out>
dctool dcp build <original-dir> <modified-dir> <out.dcp> [--no-xdelta]
dctool dcp apply <patch.dcp> <disc-dir> <out-dir> [--ignore-checksum]
```

All machine-readable commands accept `--json`. `dcp build` and `dcp apply`
accept `--progress`, which writes `PROGRESS <n>% <phase>` lines to stderr while
the JSON or human summary stays on stdout.

### IP.BIN

```bash
dctool ipbin read IP.BIN
dctool ipbin write IP.BIN IP-fixed.bin \
  --product-name "SONIC ADVENTURE" \
  --region-free --vga=on --json
```

Fields are padded with spaces to their fixed widths. Product names are stored
as Latin-1; the other fields are ASCII. An empty option value leaves the
existing field untouched. `--region` accepts `keep`, `J`, `U`, `E`, or a
combination such as `JUE`; `--region-free` is shorthand for `JUE`.

### GDI

```bash
dctool gdi info game.gdi
dctool gdi info game.gdi --output game-tracks.json --quiet
dctool gdi extract-ipbin game.gdi IP.BIN
```

`gdi info` reports track number, LBA, data/audio type, sector size, filename,
and file size. `extract-ipbin` prefers the high-density data track (LBA >=
45000), which is where Dreamcast boot sectors live.

### DCP

```bash
dctool dcp build ./disc-original ./disc-modified patch.dcp --progress
dctool dcp apply patch.dcp ./disc-original ./disc-patched --progress --json
```

Changed files become xdelta3 deltas when `xdelta3` is available; otherwise they
are stored whole. New files and `bootsector/IP.BIN` are always stored whole.
Use `--no-xdelta` to force whole-file entries.

`dctool` finds `xdelta3` in this order:

1. `--xdelta3 <path>`;
2. `DCTOOL_XDELTA3`;
3. beside the `dctool` executable (so a plugin bundle can ship both);
4. `PATH`.

Applying a DCP that contains xdelta entries without an available `xdelta3` is a
hard error rather than a silently incomplete patch.

## Build

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

The test suite uses Catch2 v2.13.10 (fetched by CMake) and covers IP.BIN field
round-trips, GDI parsing, DCP build/apply, and Zip Slip rejection.

## Credits and licence

This is a port of the Dreamcast modules from
[`M5Devs/OpenROM`](https://github.com/M5Devs/OpenROM) (GPL-3.0-or-later):

- `core/src/modules.cpp` — IP.BIN and GDI readers;
- `core/src/dcp.cpp` — DCP builder and applier;
- `core/src/zip.cpp` and `core/src/process.cpp` — miniz and subprocess helpers.

The DCP format follows Universal Dreamcast Patcher v2.1.7. See also the OpenROM
changelog entry for DCP builder compatibility:
<https://github.com/M5Devs/OpenROM/blob/main/CHANGELOG.md>.

`dctool` is licensed under the GNU General Public License v3.0 or later. See
[`LICENSE`](LICENSE).
