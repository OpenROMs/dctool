#include "catch.hpp"

#include <string>

#include "common.h"
#include "gdi_extract.h"
#include "gdi_fixture.h"
#include "iso9660_reader.h"
#include "test_util.h"

using namespace dctool;

namespace {

Iso9660 open_iso(const std::string& gdi_path, GdiDisc& disc) {
  disc = GdiDisc::open(gdi_path);
  return Iso9660([&disc](uint64_t lba, uint32_t count) {
    return disc.read_sectors(lba, count);
  });
}

}  // namespace

TEST_CASE("iso9660 parses the primary volume descriptor") {
  testutil::TempDir tmp("iso_pvd");
  auto fx = gdifix::make(tmp.path);
  GdiDisc disc;
  Iso9660 iso = open_iso(fx.gdi_path, disc);

  CHECK(iso.pvd().type_code == "CD001");
  CHECK(iso.pvd().volume_identifier == "TESTDISC");
  CHECK(iso.pvd().logical_block_size == 2048);
  CHECK(iso.pvd().volume_space_size == gdifix::kTrackSectors);
  CHECK(iso.pvd().path_table_size == 22);
  CHECK(iso.pvd().path_table_l_loc ==
        static_cast<int32_t>(gdifix::kDataLba + gdifix::kPathTableSector));

  CHECK(iso.root().is_dir());
  CHECK(iso.root().ex_loc == gdifix::kDataLba + gdifix::kRootSector);
  CHECK(iso.root().ex_len == 2048);
}

TEST_CASE("iso9660 parses the path table") {
  testutil::TempDir tmp("iso_paths");
  auto fx = gdifix::make(tmp.path);
  GdiDisc disc;
  Iso9660 iso = open_iso(fx.gdi_path, disc);

  REQUIRE(iso.paths().size() == 2);
  CHECK(iso.paths()[0].name.empty());
  CHECK(iso.paths()[0].parent == 1);
  CHECK(iso.paths()[0].ex_loc == gdifix::kDataLba + gdifix::kRootSector);
  CHECK(iso.paths()[1].name == "DIR1");
  CHECK(iso.paths()[1].ex_loc == gdifix::kDataLba + gdifix::kSubdirSector);
}

TEST_CASE("iso9660 lists directory children and finds files") {
  testutil::TempDir tmp("iso_children");
  auto fx = gdifix::make(tmp.path);
  GdiDisc disc;
  Iso9660 iso = open_iso(fx.gdi_path, disc);

  const auto root_children = iso.children(iso.root());
  REQUIRE(root_children.size() == 3);
  CHECK(root_children[0].name == "README.TXT");
  CHECK(root_children[1].name == "HELLO.BIN");
  CHECK(root_children[2].name == "DIR1");
  CHECK(root_children[2].is_dir());

  const IsoRecord readme = iso.find_record("/README.TXT");
  CHECK(readme.ex_loc == gdifix::kDataLba + gdifix::kReadmeSector);
  CHECK(readme.ex_len == fx.readme.size());
  CHECK(iso.read_file(readme) ==
        std::vector<uint8_t>(fx.readme.begin(), fx.readme.end()));

  const IsoRecord subfile = iso.find_record("/DIR1/FILE.TXT");
  CHECK(subfile.ex_loc == gdifix::kDataLba + gdifix::kSubFileSector);
  CHECK(iso.read_file(subfile) ==
        std::vector<uint8_t>(fx.subfile.begin(), fx.subfile.end()));
}

TEST_CASE("iso9660 walks the tree and reports the last TOC sector") {
  testutil::TempDir tmp("iso_tree");
  auto fx = gdifix::make(tmp.path);
  GdiDisc disc;
  Iso9660 iso = open_iso(fx.gdi_path, disc);

  const auto entries = iso.all_entries();
  REQUIRE(entries.size() == 4);
  CHECK(entries[0].path == "/README.TXT");
  CHECK(entries[1].path == "/HELLO.BIN");
  CHECK(entries[2].path == "/DIR1");
  CHECK(entries[3].path == "/DIR1/FILE.TXT");

  // Root and DIR1 each occupy one sector; the last directory record lives in
  // sector 45020, so the TOC ends one sector later.
  CHECK(iso.last_toc_sector() == gdifix::kDataLba + gdifix::kSubdirSector + 1);
}

TEST_CASE("iso9660 rejects a missing path") {
  testutil::TempDir tmp("iso_missing");
  auto fx = gdifix::make(tmp.path);
  GdiDisc disc;
  Iso9660 iso = open_iso(fx.gdi_path, disc);
  CHECK_THROWS(iso.find_record("/NOPE.TXT"));
}
