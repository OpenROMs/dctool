#pragma once

#include <string>

namespace dctool {

// Rewrites a GDI track listing in canonical form: the count line is
// recomputed, quotes and stray whitespace are removed, and every track line is
// re-emitted as "{number} {lba} {type} {sector_size} {filename} 0".
std::string gdi_repaired_listing(const std::string& gdi_path);

bool gdi_fix(const std::string& gdi_path, const std::string& out_gdi);

}  // namespace dctool
