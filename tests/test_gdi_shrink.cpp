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
