#include "catch.hpp"

#include <algorithm>
#include <fstream>
#include <string>
#include <vector>

#include "common.h"
#include "dcp_builder.h"
#include "dcp_patcher.h"
#include "test_util.h"
#include "zip.h"

using namespace dctool;

namespace {

void write_text(const testutil::fs::path& path, const std::string& text) {
  testutil::fs::create_directories(path.parent_path());
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out << text;
}

}  // namespace

TEST_CASE("DCP builder emits expected entries and skips unchanged files") {
  testutil::TempDir tmp("dcp_builder");
  const auto original = tmp.path / "orig";
  const auto modified = tmp.path / "mod";
  const auto dcp = tmp.path / "patch.dcp";
  write_text(original / "bootsector" / "IP.BIN", "ORIGINAL_BOOTSECTOR_IPBIN_HEADER_12345");
  write_text(original / "1ST_READ.BIN", "ORIGINAL_GAME_CODE_ABCDEF");
  write_text(original / "DATA" / "CONFIG.TXT", "SAME_CONFIG_DATA");
  write_text(modified / "bootsector" / "IP.BIN", "MODIFIED_BOOTSECTOR_IPBIN_HEADER_67890");
  write_text(modified / "1ST_READ.BIN", "MODIFIED_GAME_CODE_XYZ123");
  write_text(modified / "DATA" / "CONFIG.TXT", "SAME_CONFIG_DATA");
  write_text(modified / "DATA" / "NEWFILE.BIN", "NEW_FILE_ADDED_VERBATIM");

  DcpBuildOptions options;
  options.use_xdelta = false;
  const DcpBuildResult built =
      dcp_build(original.string(), modified.string(), dcp.string(), options);
  INFO(built.error);
  REQUIRE(built.success);
  CHECK(built.files_added == 3);
  CHECK(built.files_unchanged == 1);
  CHECK(built.ipbin_replaced);

  std::vector<ZipEntry> entries;
  std::string error;
  REQUIRE(zip_list(dcp.string(), entries, error));
  std::vector<std::string> names;
  for (const auto& entry : entries) names.push_back(entry.name);
  CHECK(std::find(names.begin(), names.end(), "bootsector/IP.BIN") != names.end());
  CHECK(std::find(names.begin(), names.end(), "1ST_READ.BIN") != names.end());
  CHECK(std::find(names.begin(), names.end(), "DATA/NEWFILE.BIN") != names.end());
  CHECK(std::find(names.begin(), names.end(), "DATA/CONFIG.TXT") == names.end());
}

TEST_CASE("DCP builder and patcher round-trip") {
  testutil::TempDir tmp("dcp_roundtrip");
  const auto original = tmp.path / "orig";
  const auto modified = tmp.path / "mod";
  const auto output = tmp.path / "output";
  const auto dcp = tmp.path / "patch.dcp";
  write_text(original / "bootsector" / "IP.BIN", "ORIGINAL_IPBIN");
  write_text(original / "1ST_READ.BIN", "ORIGINAL_GAME");
  write_text(original / "DATA" / "CONFIG.TXT", "SAME_CONFIG");
  write_text(modified / "bootsector" / "IP.BIN", "MODIFIED_IPBIN");
  write_text(modified / "1ST_READ.BIN", "MODIFIED_GAME");
  write_text(modified / "DATA" / "CONFIG.TXT", "SAME_CONFIG");
  write_text(modified / "DATA" / "NEWFILE.BIN", "NEW_FILE");

  DcpBuildOptions build_options;
  build_options.use_xdelta = false;
  REQUIRE(dcp_build(original.string(), modified.string(), dcp.string(),
                    build_options)
              .success);
  DcpApplyOptions apply_options;
  const DcpApplyResult applied =
      dcp_apply(dcp.string(), original.string(), output.string(), apply_options);
  INFO(applied.error);
  REQUIRE(applied.success);
  CHECK(testutil::read_text(output / "IP.BIN") == "MODIFIED_IPBIN");
  CHECK(testutil::read_text(output / "1ST_READ.BIN") == "MODIFIED_GAME");
  CHECK(testutil::read_text(output / "DATA" / "CONFIG.TXT") == "SAME_CONFIG");
  CHECK(testutil::read_text(output / "DATA" / "NEWFILE.BIN") == "NEW_FILE");
}
