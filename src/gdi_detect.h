#pragma once

#include <string>

namespace dctool {

struct GdiFormat {
  bool conversion = false;
  bool legacy_redump = false;
  std::string reason;
};

// Detects the two GDI layouts that Universal Dreamcast Patcher refuses to
// patch: Atomiswave/NAOMI conversion discs and Redump's old short-lived GDI.
GdiFormat detect_gdi_format(const std::string& gdi_path);

}  // namespace dctool
