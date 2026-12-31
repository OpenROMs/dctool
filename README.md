# dctool

`dctool` is a small C++17 command-line toolkit for Sega Dreamcast disc images.
It was extracted from the Dreamcast tooling in
[`M5Devs/OpenROM`](https://github.com/M5Devs/OpenROM) so the editor, inspector,
and patch builder can be used without the GUI.

The `.dcp` implementation is compatible with **Universal Dreamcast Patcher
(UDP) v2.1.9**. A `.dcp` is a ZIP container holding any of:

- `bootsector/IP.BIN` — a replacement boot sector;
- ordinary relative paths — whole replacement files;
- `xdelta/<relative path>.xdelta` — xdelta3 deltas against the source disc.

That is the same layout OpenROM has produced and applied since its DCP patch
builder shipped in v3.7.0.

## Commands

```text
dctool ipbin read <IP.BIN|disc.gdi|disc.cue|disc.cdi>
dctool ipbin write <in> <out> [--product-name ...] [--region-free] [--vga=on]
dctool ipbin write <disc.gdi|disc.cue|disc.cdi> --in-place [options]
dctool gdi info <game.gdi> [--output tracks.json]
dctool gdi extract-ipbin <game.gdi> <out>
dctool gdi extract <game.gdi> <out-dir> [--sorttxt] [--bootsector] [--json]
dctool gdi sorttxt <game.gdi> [out.txt] [--crit=...] [--prefix=...]
dctool gdi shrink <game.gdi> [out-dir] [--keep-backup|--no-backup] [--json]
dctool gdi fix <game.gdi> <out.gdi>
dctool gdi to-iso <game.gdi> <out.iso>
dctool dcp build <original-dir> <modified-dir> <out.dcp> [--no-xdelta]
dctool dcp apply <patch.dcp> <disc-dir> <out-dir> [--ignore-checksum]
```

All machine-readable commands accept `--json`. `dcp build` and `dcp apply`
accept `--progress`, which writes `PROGRESS <n>% <phase>` lines to stderr while
the JSON or human summary stays on stdout.

### IP.BIN

```bash
# Raw 2 KiB/32 KiB IP.BIN
dctool ipbin read IP.BIN
dctool ipbin write IP.BIN IP-fixed.bin \
  --product-name "SONIC ADVENTURE" \
  --region-free --vga=on --json

# GDI, CUE/BIN and CDI images
dctool ipbin read game.gdi
dctool ipbin read game.cue
dctool ipbin read game.cdi
dctool ipbin write game.cdi --in-place --region-free --vga=on
```

`ipbin read` signature-scans the source in 1 MiB chunks, so a 700 MB CDI is
never loaded into memory. `ipbin write --in-place` updates every IP.BIN copy it
finds in the image and leaves all other bytes untouched. Without `--in-place`,
`ipbin write` still writes a standalone IP.BIN file. CUE/BIN editing works on
the track as-is; dctool never reconstructs retail tracks from a DAT, so patched
or translated discs are not silently replaced with retail data.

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
and file size. It also warns when the dump is an Atomiswave/NAOMI conversion or
Redump's legacy short GDI. `extract-ipbin` prefers the high-density data track
(LBA >= 45000), which is where Dreamcast boot sectors live. `dcp apply` refuses
both of those layouts instead of producing a broken patch.

### GDI extraction toolkit

These commands are a C++ port of
[`gditools`](https://github.com/einsteinx2/gditools) and its bundled
`iso9660.py` parser. They read the ISO9660 filesystem that lives on the
GD-ROM's high-density data track (LBA 45000) and need no external tools.

```bash
# Extract the whole filesystem tree, plus sorttxt.txt and IP.BIN.
dctool gdi extract game.gdi ./extracted --sorttxt --bootsector

# Generate a sorttxt for burn order (stdout, or write to a file).
dctool gdi sorttxt game.gdi sorttxt.txt --biggest-outer

# Shrink a dump in place, backing up every touched file to *.bak first.
dctool gdi shrink game.gdi --keep-backup

# Rewrite a malformed track listing and merge the tracks into one ISO.
dctool gdi fix game.gdi fixed.gdi
dctool gdi to-iso game.gdi disc.iso
```

`extract` writes files under their absolute ISO9660 paths (for example
`DIR1/FILE.TXT`) and preserves each record's timestamp. `sorttxt` follows
gditools' format exactly: `{prefix}{path} {importance}` with CRLF line endings,
where the first entry is the last object written to the disc. `--crit` selects
`ex_loc` (default), `size`, or `name`; a lowercase criterion reverses the order,
and `--biggest-outer` / `--smallest-outer` are shortcuts for the size variants.
`shrink` rebuilds track01/02 as dummies, rewrites the TOC and data tracks as
2048-byte ISO files, drops the widest run of blank sectors between the directory
records and the final data track, and reports the input and output sizes. File
data keeps its original LBA, so a disc whose game files live in `track03` (Windows
CE titles such as Bust-A-Move 4) keeps every file: a sector is dropped only when
nothing in the ISO9660 tree points at it, no kept track owns it, and its payload
is all zeroes. The shrunk dump is reopened and verified (same paths, every extent
inside a data track, last file byte-identical) before the command reports success.
`to-iso` preserves the disc's absolute LBA layout so the result is a valid (if
sparse) ISO9660 image.

### DCP

```bash
dctool dcp build ./disc-original ./disc-modified patch.dcp --progress
dctool dcp apply patch.dcp ./disc-original ./disc-patched --progress --json
```

Changed files become xdelta3 deltas when `xdelta3` is available; otherwise they
are stored whole. New files and `bootsector/IP.BIN` are always stored whole.
Use `--no-xdelta` to force whole-file entries.

`dcp apply --json` reports xdelta-patched files, existing files overwritten by
whole-file entries, and newly added files separately. `bootsector/IP.BIN` is
excluded from those totals, and the patch's IP.BIN is written byte-for-byte, so
custom boot data is never trimmed.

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
round-trips (raw, GDI, CUE/BIN and CDI), GDI parsing and layout detection, DCP
build/apply counts, custom IP.BIN preservation, and Zip Slip rejection.

## Credits and licence

This is a port of the Dreamcast modules from
[`M5Devs/OpenROM`](https://github.com/M5Devs/OpenROM) (GPL-3.0-or-later):

- `core/src/modules.cpp` — IP.BIN and GDI readers;
- `core/src/dcp.cpp` — DCP builder and applier;
- `core/src/zip.cpp` and `core/src/process.cpp` — miniz and subprocess helpers.

The DCP format follows Universal Dreamcast Patcher v2.1.9. See also the OpenROM
changelog entry for DCP builder compatibility:
<https://github.com/M5Devs/OpenROM/blob/main/CHANGELOG.md>.

The `gdi extract`, `gdi sorttxt`, `gdi shrink`, `gdi fix`, and `gdi to-iso`
commands are a C++ port of [`gditools`](https://github.com/einsteinx2/gditools)
by FamilyGuy (GPL-3.0) and the bundled
[`iso9660.py`](https://github.com/barneygale/iso9660) by Barney Gale (BSD).
See [`ATTRIBUTION.md`](ATTRIBUTION.md) for details.

`dctool` is licensed under the GNU General Public License v3.0 or later. See
[`LICENSE`](LICENSE).
