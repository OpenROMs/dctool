#pragma once

#include <string>

namespace dctool {

// Blindly converts a 2352-byte/sector track into a 2048-byte/sector image
// (port of addons/bin2iso.py).
bool bin_to_iso(const std::string& bin_path, const std::string& out_iso);

// Merges every GDI track into a single 2048-byte/sector ISO, preserving the
// disc's absolute LBA layout (the "isofix" behaviour of addons/gdifix.py).
bool gdi_to_iso(const std::string& gdi_path, const std::string& out_iso);

}  // namespace dctool
