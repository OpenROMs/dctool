#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace dctool {

struct IpbinInfo {
  std::string hardware_id;
  std::string maker_id;
  std::string product_number;
  std::string product_version;
  std::string release_date;
  std::string boot_filename;
  std::string software_type;
  std::string region_code;
  std::string peripherals;
  std::string product_name;
  std::string product_name_2;
  std::vector<std::string> regions;
  std::vector<uint8_t> raw;
  // Where the 2048-byte block was found. `container` is raw, bin, gdi, cue or
  // cdi. `source_offsets` lists every copy so in-place writes can update all of
  // them (commercial discs carry several IP.BIN copies).
  std::string container;
  std::string source_path;
  std::vector<uint64_t> source_offsets;
};

IpbinInfo read_ipbin(const std::string& path);
void write_ipbin(const IpbinInfo& info, const std::string& output_path);
void write_ipbin_in_place(const IpbinInfo& info);
void set_region_free(IpbinInfo& info);
void set_regions(IpbinInfo& info, const std::string& codes);
void set_vga(IpbinInfo& info, bool enabled);
std::string ipbin_json(const IpbinInfo& info, const std::string& path);

}  // namespace dctool
