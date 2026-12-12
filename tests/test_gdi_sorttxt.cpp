#include "catch.hpp"

#include <string>

#include "gdi_fixture.h"
#include "gdi_sorttxt.h"
#include "test_util.h"

using namespace dctool;

TEST_CASE("sorttxt defaults to reverse LBA order with a dummy") {
  testutil::TempDir tmp("sorttxt_default");
  auto fx = gdifix::make(tmp.path);
  GdiSorttxtOptions options;
  const std::string text = gdi_build_sorttxt(fx.gdi_path, options);
  const std::string expected =
      "data/DIR1/FILE.TXT 1\r\n"
      "data/HELLO.BIN 2\r\n"
      "data/README.TXT 3\r\n"
      "data/0.0 4\r\n";
  CHECK(text == expected);
}

TEST_CASE("sorttxt biggest-outer sorts by descending size") {
  testutil::TempDir tmp("sorttxt_biggest");
  auto fx = gdifix::make(tmp.path);
  GdiSorttxtOptions options;
  options.crit = "ex_len";
  const std::string text = gdi_build_sorttxt(fx.gdi_path, options);
  const std::string expected =
      "data/README.TXT 1\r\n"    // 100 bytes
      "data/HELLO.BIN 2\r\n"     // 50 bytes
      "data/DIR1/FILE.TXT 3\r\n"  // 30 bytes
      "data/0.0 4\r\n";
  CHECK(text == expected);
}

TEST_CASE("sorttxt smallest-outer sorts by ascending size") {
  testutil::TempDir tmp("sorttxt_smallest");
  auto fx = gdifix::make(tmp.path);
  GdiSorttxtOptions options;
  options.crit = "EX_LEN";
  const std::string text = gdi_build_sorttxt(fx.gdi_path, options);
  const std::string expected =
      "data/DIR1/FILE.TXT 1\r\n"
      "data/HELLO.BIN 2\r\n"
      "data/README.TXT 3\r\n"
      "data/0.0 4\r\n";
  CHECK(text == expected);
}

TEST_CASE("sorttxt honours prefix, spacer and an empty dummy") {
  testutil::TempDir tmp("sorttxt_options");
  auto fx = gdifix::make(tmp.path);
  GdiSorttxtOptions options;
  options.prefix = "files";
  options.spacer = 10;
  options.dummy.clear();
  const std::string text = gdi_build_sorttxt(fx.gdi_path, options);
  const std::string expected =
      "files/DIR1/FILE.TXT 10\r\n"
      "files/HELLO.BIN 20\r\n"
      "files/README.TXT 30\r\n";
  CHECK(text == expected);
}

TEST_CASE("sorttxt accepts a custom dummy filename") {
  testutil::TempDir tmp("sorttxt_dummy");
  auto fx = gdifix::make(tmp.path);
  GdiSorttxtOptions options;
  options.dummy = "ZZZ.DAT";
  const std::string text = gdi_build_sorttxt(fx.gdi_path, options);
  CHECK(text.find("data/ZZZ.DAT 4\r\n") != std::string::npos);
}
