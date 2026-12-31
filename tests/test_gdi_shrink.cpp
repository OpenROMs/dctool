#include "catch.hpp"

#include <string>

#include "common.h"
#include "gdi_extract.h"
#include "gdi_fixture.h"
#include "gdi_reader.h"
#include "gdi_shrink.h"
#include "ipbin_editor.h"
#include "test_util.h"

using namespace dctool;

namespace {

// Temp dirs resolve differently across platforms (e.g. macOS /var ->
// /private/var), so compare canonical paths rather than raw strings.
fs::path canonical(const std::string& value) {
  return testutil::fs::weakly_canonical(from_utf8(value));
}

}  // namespace

TEST_CASE("gdishrink rewrites the dump in place and keeps backups") {
  testutil::TempDir tmp("shrink_inplace");
  // Pad the low-density tracks so the dummy replacements are still a net win.
  auto fx = gdifix::make(tmp.path, 1000, 1000);

  GdiShrinkOptions options;  // in place, backup on
  const auto result = gdi_shrink(fx.gdi_path, options);

  CHECK(result.input_size > 0);
  CHECK(result.output_size > 0);
  CHECK(result.output_size < result.input_size);
  CHECK(canonical(result.output_gdi) == canonical((tmp.path / "game.gdi").string()));

  // New tracks exist and the originals were preserved as .bak.
  CHECK(testutil::fs::exists(tmp.path / "track01.iso"));
  CHECK(testutil::fs::exists(tmp.path / "track02.bin"));
  CHECK(testutil::fs::exists(tmp.path / "track03.iso"));
  CHECK(testutil::fs::exists(tmp.path / "track04.iso"));
  CHECK(testutil::fs::exists(tmp.path / "game.gdi.bak"));
  CHECK(testutil::fs::exists(tmp.path / "track01.bin.bak"));
  CHECK(testutil::fs::exists(tmp.path / "track02.bin.bak"));
  CHECK(testutil::fs::exists(tmp.path / "track03.bin.bak"));

  // The rewritten listing has four tracks and points at the new files.
  const auto tracks = parse_gdi(fx.gdi_path);
  REQUIRE(tracks.size() == 4);
  CHECK(tracks[2].lba == 45000);
  CHECK(tracks[3].lba == static_cast<int>(result.first_file_sector));
  CHECK(testutil::fs::path(tracks[3].filename).filename() == "track04.iso");

  // The shrunk disc still exposes the original filesystem.
  const auto out = tmp.path / "extracted";
  const auto extracted = gdi_extract(fx.gdi_path, out.string(), {});
  CHECK(extracted.files == 3);
  CHECK(testutil::read_text(out / "README.TXT") == fx.readme);
  CHECK(testutil::read_text(out / "HELLO.BIN") == fx.hello);
  CHECK(testutil::read_text(out / "DIR1" / "FILE.TXT") == fx.subfile);

  // Reported output size matches what is actually on disk.
  CHECK(result.output_size == gdi_total_dumpsize(fx.gdi_path));
}

TEST_CASE("gdishrink preserves custom IP.BIN bytes") {
  testutil::TempDir tmp("shrink_ipbin");
  auto fx = gdifix::make(tmp.path, 1000, 1000);
  fx.track03[16 + 0x700] = 0xAB;
  testutil::write_bytes(fx.dir / "track03.bin", fx.track03);

  GdiShrinkOptions options;
  options.backup = false;
  gdi_shrink(fx.gdi_path, options);

  const auto shrunk = testutil::read_bytes(tmp.path / "track03.iso");
  REQUIRE(shrunk.size() > 0x700);
  CHECK(shrunk[0x700] == 0xAB);
  const auto info = read_ipbin(fx.gdi_path);
  CHECK(info.container == "gdi");
}

TEST_CASE("gdishrink --no-backup leaves no .bak files") {
  testutil::TempDir tmp("shrink_nobackup");
  auto fx = gdifix::make(tmp.path, 1000, 1000);

  GdiShrinkOptions options;
  options.backup = false;
  const auto result = gdi_shrink(fx.gdi_path, options);

  CHECK(result.output_size < result.input_size);
  CHECK_FALSE(testutil::fs::exists(tmp.path / "game.gdi.bak"));
  CHECK_FALSE(testutil::fs::exists(tmp.path / "track03.bin.bak"));
  CHECK(testutil::fs::exists(tmp.path / "track04.iso"));
}

TEST_CASE("gdishrink can write to a separate output directory") {
  testutil::TempDir tmp("shrink_outdir");
  auto fx = gdifix::make(tmp.path);
  const auto odir = tmp.path / "shrunk";

  GdiShrinkOptions options;
  options.out_dir = odir.string();
  const auto result = gdi_shrink(fx.gdi_path, options);

  CHECK(canonical(result.output_gdi) == canonical((odir / "game.gdi").string()));
  CHECK(testutil::fs::exists(odir / "track01.iso"));
  CHECK(testutil::fs::exists(odir / "track04.iso"));
  // Originals are untouched.
  CHECK(testutil::fs::exists(tmp.path / "track03.bin"));
  CHECK_FALSE(testutil::fs::exists(tmp.path / "track03.bin.bak"));
}

// Regression test for OpenROMs/dctool#1: the old shrink anchored on the last
// track's LBA, so on discs whose files live in an earlier data track it wrote a
// track03 that stopped at the directory records and silently dropped every file
// below the final track.
TEST_CASE("gdishrink keeps file data that lives before the last track") {
  testutil::TempDir tmp("shrink_wince");
  auto fx = gdifix::make_wince(tmp.path);
  const auto odir = tmp.path / "shrunk";

  GdiShrinkOptions options;
  options.out_dir = odir.string();
  const auto result = gdi_shrink(fx.gdi_path, options);

  CHECK(result.output_size < result.input_size);

  // The width of the padding after the directory records, not the distance to
  // the final track's LBA, decides where the split goes.
  CHECK(result.last_toc_sector == gdifix::kWinceLastTocSector);
  CHECK(result.first_blank_sector == gdifix::kWinceLastTocSector);
  CHECK(result.first_file_sector == gdifix::kWinceFirstFileLba);

  const auto tracks = parse_gdi(result.output_gdi);
  REQUIRE(tracks.size() == 6);
  CHECK(tracks[2].lba == static_cast<int>(gdifix::kWinceDataLba));
  CHECK(tracks[2].sector_size == 2048);
  CHECK(tracks.back().lba == static_cast<int>(result.first_file_sector));
  CHECK(tracks.back().sector_size == 2048);

  // track03 covers barely more than the TOC; the wide blank run is gone.
  CHECK(testutil::fs::file_size(odir / "track03.iso") ==
        static_cast<std::uintmax_t>(result.first_blank_sector -
                                    gdifix::kWinceDataLba) *
            2048);

  // Every file of the original tree survives with its exact bytes, including
  // the ones in track03 and the kernel from track26.
  const auto out = tmp.path / "extracted";
  const auto extracted = gdi_extract(result.output_gdi, out.string(), {});
  CHECK(extracted.files == fx.files.size());
  CHECK(extracted.directories == 3);
  for (const auto& [path, contents] : fx.files) {
    INFO("file: " << path);
    CHECK(testutil::read_text(out / path.substr(1)) == contents);
  }

  // The originals are untouched when the output goes elsewhere.
  CHECK(testutil::fs::exists(tmp.path / "track03.bin"));
  CHECK(testutil::fs::exists(tmp.path / "track26.bin"));
  CHECK_FALSE(testutil::fs::exists(tmp.path / "track03.bin.bak"));
}

TEST_CASE("gdishrink refuses to drop sectors that hold unreferenced data") {
  testutil::TempDir tmp("shrink_wince_dirty");
  auto fx = gdifix::make_wince(tmp.path);

  // A non-zero sector inside the padding is not referenced by the filesystem,
  // so it must survive: it splits the blank run and the split moves up to it.
  constexpr uint32_t kDirtySector = gdifix::kWinceDataLba + 450;
  auto track = testutil::read_bytes(tmp.path / "track03.bin");
  track[static_cast<size_t>(kDirtySector - gdifix::kWinceDataLba) * 2352 + 16] =
      0x7F;
  testutil::write_bytes(tmp.path / "track03.bin", track);

  GdiShrinkOptions options;
  options.out_dir = (tmp.path / "shrunk").string();
  const auto result = gdi_shrink(fx.gdi_path, options);

  CHECK(result.first_file_sector == kDirtySector);
  const auto shrunk = testutil::read_bytes(tmp.path / "shrunk" / "track26.iso");
  REQUIRE(shrunk.size() > 2048);
  CHECK(shrunk[0] == 0x7F);
}
