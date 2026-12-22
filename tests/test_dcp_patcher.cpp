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

TEST_CASE("DCP patcher reports overwritten and added files separately") {
  testutil::TempDir tmp("dcp_counts");
  const auto disc = tmp.path / "disc";
  const auto output = tmp.path / "output";
  const auto dcp = tmp.path / "patch.dcp";
  write_text(disc / "1ST_READ.BIN", "ORIGINAL");
  write_text(disc / "DATA" / "OLD.TXT", "OLD");
  write_text(disc / "IP.BIN", "ORIGINAL_IPBIN");

  std::vector<ZipEntry> entries;
  entries.push_back({"1ST_READ.BIN", false, false,
                     std::vector<uint8_t>{'P', 'A', 'T', 'C', 'H', 'E', 'D'}});
  entries.push_back({"DATA/NEW.TXT", false, false,
                     std::vector<uint8_t>{'N', 'E', 'W'}});
  entries.push_back({"bootsector/IP.BIN", false, false,
                     std::vector<uint8_t>{'N', 'E', 'W', '_', 'I', 'P'}});
  std::string error;
  REQUIRE(zip_create(dcp.string(), entries, error));

  const DcpApplyResult result =
      dcp_apply(dcp.string(), disc.string(), output.string());
  INFO(result.error);
  REQUIRE(result.success);
  CHECK(result.files_patched == 0);
  CHECK(result.files_overwritten == 1);
  CHECK(result.files_added == 1);
  CHECK(result.xdelta_applied == 0);
  CHECK(result.ipbin_replaced);
  CHECK_FALSE(result.ipbin_preserved);
  CHECK(testutil::read_text(output / "1ST_READ.BIN") == "PATCHED");
  CHECK(testutil::read_text(output / "DATA" / "NEW.TXT") == "NEW");
  CHECK(testutil::read_text(output / "IP.BIN") == "NEW_IP");
}

TEST_CASE("DCP patcher preserves custom bytes in a patch IP.BIN") {
  testutil::TempDir tmp("dcp_custom_ipbin");
  const auto disc = tmp.path / "disc";
  const auto output = tmp.path / "output";
  const auto dcp = tmp.path / "patch.dcp";
  testutil::fs::create_directories(disc);
  testutil::write_bytes(disc / "IP.BIN", std::vector<uint8_t>(32768, 0x11));

  std::vector<uint8_t> custom(32768, 0x22);
  custom[0x7000] = 0xBB;
  custom[0x7001] = 0xCC;
  std::vector<ZipEntry> entries;
  entries.push_back({"bootsector/IP.BIN", false, false, custom});
  std::string error;
  REQUIRE(zip_create(dcp.string(), entries, error));

  const DcpApplyResult result =
      dcp_apply(dcp.string(), disc.string(), output.string());
  INFO(result.error);
  REQUIRE(result.success);
  CHECK(result.ipbin_replaced);
  const auto written = testutil::read_bytes(output / "IP.BIN");
  REQUIRE(written.size() == 32768);
  CHECK(written[0x7000] == 0xBB);
  CHECK(written[0x7001] == 0xCC);
}

TEST_CASE("DCP patcher leaves the source IP.BIN untouched when the patch has none") {
  testutil::TempDir tmp("dcp_keep_ipbin");
  const auto disc = tmp.path / "disc";
  const auto output = tmp.path / "output";
  const auto dcp = tmp.path / "patch.dcp";
  testutil::fs::create_directories(disc);
  std::vector<uint8_t> source(32768, 0x33);
  source[0x7000] = 0xDD;
  testutil::write_bytes(disc / "IP.BIN", source);

  std::vector<ZipEntry> entries;
  entries.push_back({"1ST_READ.BIN", false, false,
                     std::vector<uint8_t>{'N', 'E', 'W'}});
  std::string error;
  REQUIRE(zip_create(dcp.string(), entries, error));

  const DcpApplyResult result =
      dcp_apply(dcp.string(), disc.string(), output.string());
  INFO(result.error);
  REQUIRE(result.success);
  CHECK_FALSE(result.ipbin_replaced);
  const auto written = testutil::read_bytes(output / "IP.BIN");
  REQUIRE(written.size() == 32768);
  CHECK(written[0x7000] == 0xDD);
}
