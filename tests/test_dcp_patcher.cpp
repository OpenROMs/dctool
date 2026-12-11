#include "catch.hpp"

#include <fstream>
#include <string>
#include <vector>

#include "common.h"
#include "dcp_patcher.h"
#include "test_util.h"
#include "zip.h"
#include "zip_test_util.h"

using namespace dctool;

namespace {

void write_text(const testutil::fs::path& path, const std::string& text) {
  testutil::fs::create_directories(path.parent_path());
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out << text;
}

void make_malicious_zip(const testutil::fs::path& path,
                        const std::string& entry_name) {
  const std::vector<uint8_t> payload = {'m', 'a', 'l', 'i', 'c', 'i', 'o', 'u', 's'};
  testutil::write_raw_zip_entry(path, entry_name, payload);
}

}  // namespace

TEST_CASE("DCP patcher rejects Zip Slip entries") {
  testutil::TempDir tmp("dcp_zipslip");
  const auto disc = tmp.path / "disc";
  const auto output = tmp.path / "output";
  testutil::fs::create_directories(disc);
  write_text(disc / "track01.bin", "dummy track data");
  const auto dcp = tmp.path / "malicious.dcp";
  make_malicious_zip(dcp, "../evil.txt");

  const DcpApplyResult result =
      dcp_apply(dcp.string(), disc.string(), output.string());
  CHECK_FALSE(result.success);
  CHECK(result.error.find("Malicious archive entry") != std::string::npos);
  CHECK_FALSE(testutil::fs::exists(tmp.path / "evil.txt"));
}

TEST_CASE("DCP patcher rejects an output directory inside the source disc") {
  testutil::TempDir tmp("dcp_output_inside");
  const auto disc = tmp.path / "disc";
  testutil::fs::create_directories(disc);
  const auto dcp = tmp.path / "empty.dcp";
  std::vector<ZipEntry> entries;
  std::string error;
  REQUIRE(zip_create(dcp.string(), entries, error));

  const DcpApplyResult result =
      dcp_apply(dcp.string(), disc.string(), (disc / "patched").string());
  CHECK_FALSE(result.success);
  CHECK(result.error.find("outside the source disc") != std::string::npos);
  CHECK_FALSE(testutil::fs::exists(disc / "patched"));
}
