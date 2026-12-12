#include "catch.hpp"

#include <string>

#include "common.h"
#include "gdi_extract.h"
#include "gdi_fixture.h"
#include "gdi_to_iso.h"
#include "test_util.h"

using namespace dctool;

TEST_CASE("gdi extract writes the filesystem tree") {
  testutil::TempDir tmp("extract_tree");
  auto fx = gdifix::make(tmp.path);
  const auto out = tmp.path / "out";

  GdiExtractOptions options;
  const auto result = gdi_extract(fx.gdi_path, out.string(), options);

  CHECK(result.files == 3);
  CHECK(result.directories == 1);
  CHECK(testutil::read_text(out / "README.TXT") == fx.readme);
  CHECK(testutil::read_text(out / "HELLO.BIN") == fx.hello);
  CHECK(testutil::read_text(out / "DIR1" / "FILE.TXT") == fx.subfile);
  CHECK_FALSE(testutil::fs::exists(out / "sorttxt.txt"));
  CHECK_FALSE(testutil::fs::exists(out / "IP.BIN"));
}

TEST_CASE("gdi extract can also emit sorttxt and IP.BIN") {
  testutil::TempDir tmp("extract_extra");
  auto fx = gdifix::make(tmp.path);
  const auto out = tmp.path / "out";

  GdiExtractOptions options;
  options.sorttxt = true;
  options.bootsector = true;
  gdi_extract(fx.gdi_path, out.string(), options);

  const std::string expected =
      "data/DIR1/FILE.TXT 1\r\n"
      "data/HELLO.BIN 2\r\n"
      "data/README.TXT 3\r\n"
      "data/0.0 4\r\n";
  CHECK(testutil::read_text(out / "sorttxt.txt") == expected);

  const auto ipbin = testutil::read_bytes(out / "IP.BIN");
  CHECK(ipbin == fx.ipbin);
}

TEST_CASE("gdi to-iso merges the tracks into a sparse ISO") {
  testutil::TempDir tmp("to_iso");
  auto fx = gdifix::make(tmp.path);
  const auto iso_path = tmp.path / "disc.iso";

  REQUIRE(gdi_to_iso(fx.gdi_path, iso_path.string()));

  const auto data = testutil::read_bytes(iso_path);
  const uint64_t expected_size =
      static_cast<uint64_t>(gdifix::kDataLba + gdifix::kTrackSectors) * 2048;
  CHECK(data.size() == expected_size);

  // PVD is mirrored at sector 16 by the wormhole.
  CHECK(std::string(reinterpret_cast<const char*>(data.data() + 16 * 2048 + 1),
                    5) == "CD001");
  // IP.BIN sits at sector 0.
  CHECK(std::string(reinterpret_cast<const char*>(data.data()), 15) ==
        "SEGA SEGAKATANA");
  // The gap before LBA 45000 is zero-filled.
  CHECK(data[40000 * 2048] == 0);
}

TEST_CASE("bin_to_iso strips the raw sector header") {
  testutil::TempDir tmp("bin2iso");
  std::vector<uint8_t> raw(2352, 0);
  for (int i = 0; i < 2048; ++i) raw[16 + i] = static_cast<uint8_t>(i & 0xFF);
  testutil::write_bytes(tmp.path / "track.bin", raw);

  const auto out = tmp.path / "track.iso";
  REQUIRE(bin_to_iso((tmp.path / "track.bin").string(), out.string()));
  const auto data = testutil::read_bytes(out);
  REQUIRE(data.size() == 2048);
  CHECK(data[0] == 0);
  CHECK(data[255] == 255);
}
