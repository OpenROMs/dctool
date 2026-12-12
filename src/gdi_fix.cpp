#include "gdi_fix.h"

#include <fstream>
#include <sstream>
#include <stdexcept>

#include "common.h"
#include "gdi_reader.h"

namespace dctool {

std::string gdi_repaired_listing(const std::string& gdi_path) {
  const std::vector<GdiTrack> tracks = parse_gdi(gdi_path);
  if (tracks.empty()) {
    throw std::runtime_error("GDI has no tracks: " + gdi_path);
  }
  bool has_data_track = false;
  for (const auto& track : tracks) {
    if (track.lba == 45000) has_data_track = true;
  }
  if (!has_data_track) {
    throw std::runtime_error("Invalid GDI: no track at LBA 45000.");
  }

  const fs::path gdi_dir =
      fs::weakly_canonical(from_utf8(gdi_path)).parent_path();
  std::ostringstream out;
  out << tracks.size() << "\n";
  for (const auto& track : tracks) {
    std::error_code ec;
    fs::path relative = fs::relative(from_utf8(track.filename), gdi_dir, ec);
    if (ec || relative.empty()) relative = from_utf8(track.filename).filename();
    const int type = track.track_type == 4 ? 4 : 0;
    out << track.number << ' ' << track.lba << ' ' << type << ' '
        << track.sector_size << ' ' << relative.generic_string() << " 0\n";
  }
  return out.str();
}

bool gdi_fix(const std::string& gdi_path, const std::string& out_gdi) {
  const std::string text = gdi_repaired_listing(gdi_path);
  std::ofstream out(from_utf8(out_gdi), std::ios::binary | std::ios::trunc);
  if (!out) throw std::runtime_error("Cannot write " + out_gdi);
  out.write(text.data(), static_cast<std::streamsize>(text.size()));
  return static_cast<bool>(out);
}

}  // namespace dctool
