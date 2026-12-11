#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace dctool {

struct GdiTrack {
  int number = 0;
  int lba = 0;
  int track_type = 0;
  int sector_size = 0;
  std::string filename;
  int64_t filesize = 0;
};

std::vector<GdiTrack> parse_gdi(const std::string& gdi_path);
std::vector<uint8_t> extract_ipbin_from_gdi(const std::string& gdi_path);
std::string gdi_json(const std::string& gdi_path);

}  // namespace dctool
