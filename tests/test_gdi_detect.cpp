#include "catch.hpp"

#include <string>
#include <vector>

#include "dcp_patcher.h"
#include "gdi_detect.h"
#include "gdi_fixture.h"
#include "test_util.h"
#include "zip.h"

using namespace dctool;

TEST_CASE("detect_gdi_format accepts a normal TOSEC-style GDI") {
  testutil::TempDir tmp("gdi_detect_normal");
  const auto fx = gdifix::make(tmp.path / "disc");
  const GdiFormat format = detect_gdi_format(fx.gdi_path);
  CHECK_FALSE(format.conversion);
  CHECK_FALSE(format.legacy_redump);
}

TEST_CASE("detect_gdi_format finds an Atomiswave/NAOMI conversion") {
  testutil::TempDir tmp("gdi_detect_conversion");
  const auto fx = gdifix::make(tmp.path / "disc", 1, 1, 1);
  const GdiFormat format = detect_gdi_format(fx.gdi_path);
  CHECK(format.conversion);
  CHECK_FALSE(format.legacy_redump);
  CHECK(format.reason.find("Atomiswave") != std::string::npos);
}

TEST_CASE("detect_gdi_format finds Redump's legacy short GDI") {
  testutil::TempDir tmp("gdi_detect_legacy");
  const auto fx = gdifix::make(tmp.path / "disc");
  testutil::write_text(
      fx.dir / "game.gdi",
      "3\n"
      "1 0 4 2352 track01.bin 0\n"
      "2 1 0 2352 track02.bin 0\n"
      "3 45000 4 2352 track03.bin 0\n");
  const GdiFormat format = detect_gdi_format(fx.gdi_path);
  CHECK(format.legacy_redump);
  CHECK_FALSE(format.conversion);
}

TEST_CASE("DCP apply rejects conversion and legacy GDI sources") {
  testutil::TempDir tmp("gdi_detect_apply");
  const auto fx = gdifix::make(tmp.path / "disc", 1, 1, 1);
  const auto dcp = tmp.path / "empty.dcp";
  std::vector<ZipEntry> entries;
  std::string error;
  REQUIRE(zip_create(dcp.string(), entries, error));

  const DcpApplyResult conversion =
      dcp_apply(dcp.string(), fx.dir.string(), (tmp.path / "out1").string());
  CHECK_FALSE(conversion.success);
  CHECK(conversion.error.find("Atomiswave") != std::string::npos);

  testutil::write_text(
      fx.dir / "game.gdi",
      "3\n"
      "1 0 4 2352 track01.bin 0\n"
      "2 1 0 2352 track02.bin 0\n"
      "3 45000 4 2352 track03.bin 0\n");
  const DcpApplyResult legacy =
      dcp_apply(dcp.string(), fx.dir.string(), (tmp.path / "out2").string());
  CHECK_FALSE(legacy.success);
  CHECK(legacy.error.find("Redump") != std::string::npos);
}
