#pragma once

#include <string>
#include <vector>

#include "iso9660_reader.h"

namespace dctool {

struct GdiSorttxtOptions {
  std::string crit = "ex_loc";  // ex_loc, ex_len/size, name (case toggles order)
  std::string prefix = "data";
  std::string dummy = "0.0";
  int spacer = 1;
};

// Builds the sorttxt text from an already-parsed tree. Kept separate from the
// GDI plumbing so it can be unit-tested without a disc image.
std::string build_sorttxt_from_entries(
    const std::vector<Iso9660::TreeEntry>& entries,
    const GdiSorttxtOptions& options);

std::string gdi_build_sorttxt(const std::string& gdi_path,
                              const GdiSorttxtOptions& options);

}  // namespace dctool
