# Attribution

`dctool` includes code ported from the following projects. Each port is a
logical rewrite in C++17 rather than a line-by-line translation, but the
behaviour and output formats are intended to match the originals.

## gditools

- **Used for:** GDI extraction, sorttxt generation, shrink, fix, and GDI-to-ISO
  conversion (`src/gdi_extract.cpp`, `src/gdi_sorttxt.cpp`,
  `src/gdi_shrink.cpp`, `src/gdi_fix.cpp`, `src/gdi_to_iso.cpp`).
- **Original author:** FamilyGuy, 2014-2015.
- **License:** GNU General Public License v3.0.
- **Source:** <https://github.com/einsteinx2/gditools>

## iso9660.py

- **Used for:** ISO9660 filesystem parsing — primary volume descriptor, path
  table, and directory record handling (`src/iso9660_reader.cpp`).
- **Original author:** Barney Gale.
- **License:** BSD.
- **Source:** <https://github.com/barneygale/iso9660>

## OpenROM

- **Used for:** IP.BIN and GDI readers, the DCP builder/applier, and the miniz
  and subprocess helpers (`src/ipbin_editor.cpp`, `src/gdi_reader.cpp`,
  `src/dcp_builder.cpp`, `src/dcp_patcher.cpp`, `src/zip.cpp`,
  `src/process_runner.cpp`).
- **License:** GNU General Public License v3.0 or later.
- **Source:** <https://github.com/M5Devs/OpenROM>
