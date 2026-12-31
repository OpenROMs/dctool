#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "gdi_reader.h"

namespace dctool {

struct GdiShrinkOptions {
  std::string out_dir;  // empty means shrink in place
  bool backup = true;
  bool erase_backup = false;
  bool verbose = true;
};

struct GdiShrinkResult {
  uint64_t input_size = 0;
  uint64_t output_size = 0;
  std::string output_gdi;
  uint64_t first_blank_sector = 0;  // first sector of the dropped blank run
  uint64_t first_file_sector = 0;   // new LBA of the final data track
  uint64_t last_toc_sector = 0;     // first sector after the directories
};

// Shrinks a GDI dump the way GD MENU Card Manager's GdiShrinker does: rebuilds
// track01/02 as dummies, rewrites the TOC and game-data tracks as 2048-byte ISO
// files, and drops the widest run of blank sectors between the directory
// structures and the final data track. File data keeps its original LBA, so the
// filesystem stays valid. When shrinking in place every touched file is moved to
// "<name>.bak" first unless options.backup is false.
GdiShrinkResult gdi_shrink(const std::string& gdi_path,
                           const GdiShrinkOptions& options);

// Total size of a GDI dump: the .gdi file plus every referenced track.
uint64_t gdi_total_dumpsize(const std::string& gdi_path);

// Serialises tracks in gditools' canonical "{n} {lba} {type} {mode} {file} 0"
// format.
std::string gen_new_gdifile(const std::vector<GdiTrack>& tracks);

std::vector<uint8_t> dummy_data_track();
std::vector<uint8_t> dummy_audio_track();

}  // namespace dctool
