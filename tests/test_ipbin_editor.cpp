#include "catch.hpp"

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

#include "common.h"
#include "gdi_fixture.h"
#include "ipbin_editor.h"
#include "test_util.h"

using namespace dctool;

namespace {

void put_field(std::vector<uint8_t>& data, size_t offset, const std::string& value,
               size_t length) {
  std::vector<uint8_t> padded(length, 0x20);
  std::memcpy(padded.data(), value.data(),
              std::min(value.size(), padded.size()));
  std::memcpy(data.data() + offset, padded.data(), length);
}

std::vector<uint8_t> make_ipbin() {
  std::vector<uint8_t> data(2048, 0x20);
  put_field(data, 0x00, "SEGA SEGAKATANA", 16);
  put_field(data, 0x10, "SEGA ENTERPRISES", 16);
  put_field(data, 0x20, "T-12345", 10);
  put_field(data, 0x2A, "V1.000", 6);
  put_field(data, 0x30, "20240101", 8);
  put_field(data, 0x38, "1ST_READ", 8);
  put_field(data, 0x40, "00000000", 8);
  put_field(data, 0x50, "JUE", 8);
  put_field(data, 0x58, "00000000", 8);
  put_field(data, 0x60, "SONIC", 16);
  put_field(data, 0x70, "ADVENTURE", 16);
  return data;
}

}  // namespace

TEST_CASE("read_ipbin decodes all fields and regions") {
  testutil::TempDir tmp("ipbin_read");
  const auto path = tmp.path / "IP.BIN";
  testutil::write_bytes(path, make_ipbin());

  const auto info = read_ipbin(to_utf8(path));
  CHECK(info.hardware_id == "SEGA SEGAKATANA");
  CHECK(info.maker_id == "SEGA ENTERPRISES");
  CHECK(info.product_number == "T-12345");
  CHECK(info.product_version == "V1.000");
  CHECK(info.release_date == "20240101");
  CHECK(info.boot_filename == "1ST_READ");
  CHECK(info.software_type == "00000000");
  CHECK(info.region_code == "JUE");
  CHECK(info.peripherals == "00000000");
  CHECK(info.product_name == "SONIC");
  CHECK(info.product_name_2 == "ADVENTURE");
  CHECK(info.regions ==
        std::vector<std::string>({"Japan", "USA", "Europe"}));
  CHECK(info.raw.size() == 2048);
}

TEST_CASE("region free and VGA edits round trip through write_ipbin") {
  testutil::TempDir tmp("ipbin_write");
  const auto input = tmp.path / "IP.BIN";
  const auto output = tmp.path / "IP_OUT.BIN";
  testutil::write_bytes(input, make_ipbin());

  auto info = read_ipbin(to_utf8(input));
  set_region_free(info);
  set_vga(info, true);
  CHECK(info.regions ==
        std::vector<std::string>({"Japan", "USA", "Europe"}));
  CHECK(info.peripherals == "00000010");
  write_ipbin(info, to_utf8(output));

  const auto written = read_ipbin(to_utf8(output));
  CHECK(written.region_code == "JUE");
  CHECK(written.peripherals == "00000010");
  CHECK(written.product_name == "SONIC");
}

TEST_CASE("VGA can be disabled again") {
  testutil::TempDir tmp("ipbin_vga_off");
  const auto input = tmp.path / "IP.BIN";
  testutil::write_bytes(input, make_ipbin());
  auto info = read_ipbin(to_utf8(input));
  set_vga(info, true);
  set_vga(info, false);
  CHECK(info.peripherals == "00000000");
}

TEST_CASE("Latin-1 product names round trip without loss") {
  testutil::TempDir tmp("ipbin_latin1");
  const auto input = tmp.path / "IP.BIN";
  const auto output = tmp.path / "IP_OUT.BIN";
  auto data = make_ipbin();
  put_field(data, 0x60, "POK\xE9MON", 16);
  testutil::write_bytes(input, data);

  const auto info = read_ipbin(to_utf8(input));
  CHECK(info.product_name == "POK\xC3\xA9MON");
  write_ipbin(info, to_utf8(output));

  const auto written = testutil::read_bytes(output);
  CHECK(written[0x60 + 3] == 0xE9);
}

TEST_CASE("read_ipbin rejects a non Dreamcast image") {
  testutil::TempDir tmp("ipbin_invalid");
  const auto path = tmp.path / "bad.bin";
  testutil::write_bytes(path, std::vector<uint8_t>(2048, 0x20));
  try {
    read_ipbin(to_utf8(path));
    FAIL("expected a runtime_error");
  } catch (const std::runtime_error& error) {
    CHECK(std::string(error.what()).find("Not a valid Dreamcast IP.BIN") !=
          std::string::npos);
  }
}

TEST_CASE("read_ipbin finds every IP.BIN copy in a CDI") {
  testutil::TempDir tmp("ipbin_cdi");
  const auto cdi = tmp.path / "disc.cdi";
  std::vector<uint8_t> image(2 * 1024 * 1024, 0xAA);
  const size_t first = 1234567;
  const size_t second = 1500000;
  const auto ip = make_ipbin();
  std::memcpy(image.data() + first, ip.data(), ip.size());
  std::memcpy(image.data() + second, ip.data(), ip.size());
  testutil::write_bytes(cdi, image);

  auto info = read_ipbin(to_utf8(cdi));
  CHECK(info.container == "cdi");
  REQUIRE(info.source_offsets.size() == 2);
  CHECK(info.source_offsets[0] == first);
  CHECK(info.source_offsets[1] == second);

  set_vga(info, true);
  write_ipbin_in_place(info);

  const auto written = testutil::read_bytes(cdi);
  CHECK(written[first + 0x58 + 7] == '0');
  CHECK(written[first + 0x58 + 6] == '1');
  CHECK(written[second + 0x58 + 6] == '1');
  CHECK(written[first + 2048] == 0xAA);
  CHECK(written[second + 2048] == 0xAA);
}

TEST_CASE("read_ipbin reads and edits a CUE/BIN data track") {
  testutil::TempDir tmp("ipbin_cue");
  const auto track = tmp.path / "track01.bin";
  const auto cue = tmp.path / "disc.cue";
  auto image = make_ipbin();
  image.resize(4096, 0x55);
  testutil::write_bytes(track, image);
  testutil::write_text(cue,
                       "FILE \"track01.bin\" BINARY\n"
                       "  TRACK 01 MODE1/2352\n"
                       "    INDEX 01 00:00:00\n");

  auto info = read_ipbin(to_utf8(cue));
  CHECK(info.container == "cue");
  REQUIRE(info.source_offsets.size() == 1);
  CHECK(info.source_offsets[0] == 0);

  set_region_free(info);
  write_ipbin_in_place(info);

  const auto written = testutil::read_bytes(track);
  CHECK(written[0x50] == 'J');
  CHECK(written[0x51] == 'U');
  CHECK(written[0x52] == 'E');
  CHECK(written[0x800] == 0x55);
}

TEST_CASE("read_ipbin reads and edits the high-density GDI track") {
  testutil::TempDir tmp("ipbin_gdi");
  const auto fx = gdifix::make(tmp.path / "disc");
  auto info = read_ipbin(fx.gdi_path);
  CHECK(info.container == "gdi");
  REQUIRE(info.source_offsets.size() == 1);
  CHECK(info.source_offsets[0] == 16);

  set_region_free(info);
  write_ipbin_in_place(info);

  const auto written = testutil::read_bytes(fx.dir / "track03.bin");
  CHECK(written[16 + 0x50] == 'J');
  CHECK(written[16 + 0x51] == 'U');
  CHECK(written[16 + 0x52] == 'E');
}
