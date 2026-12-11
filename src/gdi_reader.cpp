#include "gdi_reader.h"

#include <fstream>
#include <sstream>
#include <stdexcept>

#include "common.h"

namespace dctool {
namespace {

std::string strip_quotes(const std::string& value) {
  if (value.size() >= 2) {
    const char first = value.front();
    const char last = value.back();
    if ((first == '"' && last == '"') || (first == '\'' && last == '\'')) {
      return value.substr(1, value.size() - 2);
    }
  }
  return value;
}

}  // namespace

std::vector<GdiTrack> parse_gdi(const std::string& gdi_path) {
  const fs::path file = from_utf8(gdi_path);
  if (!path_exists(file)) {
    throw std::runtime_error("GDI file not found: " + gdi_path);
  }
  std::ifstream in(file);
  if (!in) {
    throw std::runtime_error("GDI file not found: " + gdi_path);
  }
  std::vector<std::string> lines;
  std::string line;
  while (std::getline(in, line)) {
    if (!trim(line).empty()) lines.push_back(line);
  }
  std::vector<GdiTrack> tracks;
  if (lines.empty()) return tracks;
  const fs::path gdi_dir = fs::weakly_canonical(file).parent_path();
  for (size_t i = 1; i < lines.size(); ++i) {
    std::istringstream iss(lines[i]);
    std::vector<std::string> parts;
    std::string token;
    while (iss >> token) parts.push_back(token);
    if (parts.size() < 5) continue;
    try {
      GdiTrack track;
      track.number = std::stoi(parts[0]);
      track.lba = std::stoi(parts[1]);
      track.track_type = std::stoi(parts[2]);
      track.sector_size = std::stoi(parts[3]);
      const std::string name = strip_quotes(parts[4]);
      const fs::path track_path = gdi_dir / from_utf8(name);
      track.filename = to_utf8(track_path);
      track.filesize = path_exists(track_path)
                           ? static_cast<int64_t>(path_size(track_path))
                           : 0;
      tracks.push_back(track);
    } catch (...) {
    }
  }
  return tracks;
}

std::vector<uint8_t> extract_ipbin_from_gdi(const std::string& gdi_path) {
  const auto tracks = parse_gdi(gdi_path);
  std::vector<GdiTrack> data_tracks;
  for (const auto& track : tracks) {
    if (track.track_type == 4) data_tracks.push_back(track);
  }
  if (data_tracks.empty()) {
    throw std::runtime_error("No data tracks found in GDI.");
  }
  std::vector<GdiTrack> hd_tracks;
  for (const auto& track : data_tracks) {
    if (track.lba >= 45000) hd_tracks.push_back(track);
  }
  if (hd_tracks.empty()) hd_tracks = data_tracks;
  const GdiTrack& track = hd_tracks.front();
  if (!path_exists(from_utf8(track.filename))) {
    throw std::runtime_error("Track file not found: " + track.filename);
  }
  std::ifstream in(from_utf8(track.filename), std::ios::binary);
  if (!in) {
    throw std::runtime_error("Track file not found: " + track.filename);
  }
  if (track.sector_size == 2352) {
    std::vector<uint8_t> sector(2352);
    in.read(reinterpret_cast<char*>(sector.data()),
            static_cast<std::streamsize>(sector.size()));
    if (in.gcount() < 2352) {
      throw std::runtime_error("Track file too small to read sector.");
    }
    return std::vector<uint8_t>(sector.begin() + 16, sector.begin() + 16 + 2048);
  }
  std::vector<uint8_t> data(2048);
  in.read(reinterpret_cast<char*>(data.data()),
          static_cast<std::streamsize>(data.size()));
  if (in.gcount() < 2048) {
    throw std::runtime_error("Track file too small to read 2048 bytes.");
  }
  return data;
}

std::string gdi_json(const std::string& gdi_path) {
  const auto tracks = parse_gdi(gdi_path);
  std::ostringstream os;
  os << "[";
  for (size_t i = 0; i < tracks.size(); ++i) {
    if (i) os << ",";
    const auto& track = tracks[i];
    os << "{";
    os << "\"number\":" << track.number << ",";
    os << "\"lba\":" << track.lba << ",";
    os << "\"type\":" << json_string(track.track_type == 4 ? "Data" : "Audio")
       << ",";
    os << "\"sector_size\":" << track.sector_size << ",";
    os << "\"filename\":"
       << json_string(basename(from_utf8(track.filename))) << ",";
    os << "\"filesize\":" << track.filesize;
    os << "}";
  }
  os << "]";
  return os.str();
}

}  // namespace dctool
