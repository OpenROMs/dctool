#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "gdi_reader.h"
#include "iso9660_reader.h"

namespace dctool {

// A virtual 2048-byte/sector view over a GDI dump. It reproduces the
// WormHoleFile/AppendedFiles layering from gditools.py so that logical LBAs
// line up with the disc's absolute LBAs:
//   * logical sectors [0, 32) mirror the first sectors of the data track
//     (the "wormhole" that exposes IP.BIN and the PVD at sector 16);
//   * logical sectors at/after the data track's LBA map to that track;
//   * an optional trailing track is appended after the data track.
class GdiDisc {
 public:
  static GdiDisc open(const std::string& gdi_path);
  static GdiDisc from_tracks(std::vector<GdiTrack> tracks);

  const std::vector<GdiTrack>& tracks() const { return tracks_; }
  const GdiTrack& data_track() const { return tracks_[data_index_]; }
  const GdiTrack& appended_track() const { return tracks_.back(); }
  bool has_appended_track() const { return has_appended_; }
  int64_t data_lba() const { return data_lba_; }
  uint64_t data_sectors() const { return data_sectors_; }
  uint64_t appended_lba() const { return appended_lba_; }
  uint64_t appended_sectors() const { return appended_sectors_; }

  // Reads `count` logical sectors, zero-filling anything the dump omits.
  std::vector<uint8_t> read_sectors(uint64_t lba, uint32_t count) const;
  std::vector<uint8_t> read_bytes(uint64_t offset, uint64_t length) const;
  uint64_t total_bytes() const;

 private:
  void index_tracks();
  std::vector<uint8_t> read_from_track(const GdiTrack& track,
                                       uint64_t byte_offset,
                                       uint64_t length) const;

  std::vector<GdiTrack> tracks_;
  size_t data_index_ = 0;
  int64_t data_lba_ = 45000;
  uint64_t data_sectors_ = 0;
  bool has_appended_ = false;
  uint64_t appended_lba_ = 0;
  uint64_t appended_sectors_ = 0;
};

struct GdiExtractOptions {
  bool sorttxt = false;
  bool bootsector = false;
};

struct GdiExtractResult {
  size_t files = 0;
  size_t directories = 0;
  uint64_t bytes = 0;
};

// Extracts every file in the ISO9660 tree to out_dir, recreating directories
// as needed (mirrors gditools' dump_all_files()).
GdiExtractResult gdi_extract(const std::string& gdi_path,
                             const std::string& out_dir,
                             const GdiExtractOptions& options);

}  // namespace dctool
