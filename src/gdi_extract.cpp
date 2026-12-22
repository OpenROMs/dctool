#include "gdi_extract.h"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <stdexcept>

#include "common.h"
#include "gdi_sorttxt.h"

namespace dctool {
namespace {

constexpr uint32_t kSectorSize = 2048;
constexpr uint32_t kWormholeSectors = 32;
constexpr uint64_t kStreamChunk = 1u << 20;

uint32_t payload_offset(int sector_size) {
  if (sector_size == 2352) return 16;
  if (sector_size == 2336) return 8;
  return 0;
}

uint32_t effective_sector_size(int sector_size) {
  return sector_size > 0 ? static_cast<uint32_t>(sector_size) : kSectorSize;
}

// Days since 1970-01-01 for a proleptic Gregorian date (Howard Hinnant).
int64_t days_from_civil(int64_t y, unsigned m, unsigned d) {
  y -= m <= 2;
  const int64_t era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = static_cast<unsigned>(y - era * 400);
  const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + static_cast<int64_t>(doe) - 719468;
}

bool iso_timestamp(const std::array<uint8_t, 7>& dt, int64_t& out) {
  const int year = static_cast<int>(dt[0]) + 1900;
  const int month = dt[1];
  const int day = dt[2];
  const int hour = dt[3];
  const int minute = dt[4];
  const int second = dt[5];
  const int tz_quarters = static_cast<int8_t>(dt[6]);
  if (month < 1 || month > 12 || day < 1 || day > 31 || hour > 23 ||
      minute > 59 || second > 59) {
    return false;
  }
  const int64_t days = days_from_civil(year, static_cast<unsigned>(month),
                                       static_cast<unsigned>(day));
  const int64_t seconds = days * 86400 + hour * 3600 + minute * 60 + second;
  out = seconds - static_cast<int64_t>(tz_quarters) * 15 * 60;
  return true;
}

void apply_timestamp(const fs::path& path, const std::array<uint8_t, 7>& dt) {
  int64_t epoch = 0;
  if (!iso_timestamp(dt, epoch)) return;
  std::error_code ec;
  const auto target = std::chrono::system_clock::from_time_t(
      static_cast<std::time_t>(epoch));
  const auto now_sys = std::chrono::system_clock::now();
  const auto now_file = fs::file_time_type::clock::now();
  fs::last_write_time(path, now_file + (target - now_sys), ec);
}

}  // namespace

GdiDisc GdiDisc::open(const std::string& gdi_path) {
  return from_tracks(parse_gdi(gdi_path));
}

GdiDisc GdiDisc::from_tracks(std::vector<GdiTrack> tracks) {
  GdiDisc disc;
  disc.tracks_ = std::move(tracks);
  disc.index_tracks();
  return disc;
}

void GdiDisc::index_tracks() {
  if (tracks_.empty()) {
    throw std::runtime_error("GDI has no tracks.");
  }
  bool found = false;
  for (size_t i = 0; i < tracks_.size(); ++i) {
    if (tracks_[i].lba == 45000) {
      data_index_ = i;
      found = true;
      break;
    }
  }
  if (!found) {
    throw std::runtime_error("Invalid GDI: no track at LBA 45000.");
  }
  const GdiTrack& data = tracks_[data_index_];
  data_lba_ = data.lba;
  data_sectors_ =
      static_cast<uint64_t>(data.filesize) / effective_sector_size(data.sector_size);

  has_appended_ = tracks_.size() > static_cast<size_t>(data.number) &&
                  tracks_.size() > data_index_ + 1;
  if (has_appended_) {
    const GdiTrack& last = tracks_.back();
    appended_lba_ = static_cast<uint64_t>(last.lba);
    appended_sectors_ =
        static_cast<uint64_t>(last.filesize) / effective_sector_size(last.sector_size);
  }
}

std::vector<uint8_t> GdiDisc::read_from_track(const GdiTrack& track,
                                              uint64_t byte_offset,
                                              uint64_t length) const {
  std::vector<uint8_t> out;
  if (length == 0) return out;
  std::ifstream in(from_utf8(track.filename), std::ios::binary);
  if (!in) return out;
  const uint32_t sector_size = effective_sector_size(track.sector_size);
  const uint32_t offset = payload_offset(track.sector_size);
  out.reserve(static_cast<size_t>(length));
  while (length > 0) {
    const uint64_t sector = byte_offset / kSectorSize;
    const uint64_t intra = byte_offset % kSectorSize;
    const uint64_t chunk = std::min<uint64_t>(length, kSectorSize - intra);
    const uint64_t physical = sector * sector_size + offset + intra;
    in.seekg(static_cast<std::streamoff>(physical), std::ios::beg);
    if (!in) break;
    std::vector<uint8_t> temp(static_cast<size_t>(chunk));
    in.read(reinterpret_cast<char*>(temp.data()),
            static_cast<std::streamsize>(chunk));
    const auto got = static_cast<size_t>(in.gcount());
    out.insert(out.end(), temp.begin(), temp.begin() + got);
    if (got < chunk) break;
    byte_offset += chunk;
    length -= chunk;
  }
  return out;
}

std::vector<uint8_t> GdiDisc::read_sectors(uint64_t lba, uint32_t count) const {
  std::vector<uint8_t> out(static_cast<size_t>(count) * kSectorSize, 0);
  const uint64_t end = lba + count;

  auto resolve = [&](uint64_t sector, const GdiTrack*& track,
                     uint64_t& track_offset) -> bool {
    if (sector < kWormholeSectors) {
      track = &data_track();
      track_offset = sector * kSectorSize;
      return true;
    }
    if (sector >= static_cast<uint64_t>(data_lba_) &&
        sector < static_cast<uint64_t>(data_lba_) + data_sectors_) {
      track = &data_track();
      track_offset = (sector - static_cast<uint64_t>(data_lba_)) * kSectorSize;
      return true;
    }
    if (has_appended_ && sector >= appended_lba_ &&
        sector < appended_lba_ + appended_sectors_) {
      track = &appended_track();
      track_offset = (sector - appended_lba_) * kSectorSize;
      return true;
    }
    track = nullptr;
    track_offset = 0;
    return false;
  };

  uint64_t current = lba;
  while (current < end) {
    const GdiTrack* track = nullptr;
    uint64_t track_offset = 0;
    const bool sourced = resolve(current, track, track_offset);
    uint64_t run_end = current + 1;
    while (run_end < end) {
      const GdiTrack* next_track = nullptr;
      uint64_t next_offset = 0;
      const bool next_sourced = resolve(run_end, next_track, next_offset);
      if (next_sourced != sourced || next_track != track ||
          next_offset != track_offset + (run_end - current) * kSectorSize) {
        break;
      }
      ++run_end;
    }
    if (sourced && track != nullptr) {
      const uint64_t bytes = (run_end - current) * kSectorSize;
      std::vector<uint8_t> data = read_from_track(*track, track_offset, bytes);
      const size_t base = static_cast<size_t>((current - lba) * kSectorSize);
      const size_t copy = std::min(data.size(), out.size() - base);
      std::copy(data.begin(), data.begin() + copy, out.begin() + base);
    }
    current = run_end;
  }
  return out;
}

std::vector<uint8_t> GdiDisc::read_bytes(uint64_t offset, uint64_t length) const {
  if (length == 0) return {};
  const uint64_t start_sector = offset / kSectorSize;
  const uint64_t intra = offset % kSectorSize;
  const uint64_t sectors = (intra + length + kSectorSize - 1) / kSectorSize;
  const std::vector<uint8_t> data =
      read_sectors(start_sector, static_cast<uint32_t>(sectors));
  if (data.size() <= intra) return {};
  const uint64_t available = data.size() - intra;
  const uint64_t take = std::min(length, available);
  return std::vector<uint8_t>(data.begin() + static_cast<std::ptrdiff_t>(intra),
                              data.begin() +
                                  static_cast<std::ptrdiff_t>(intra + take));
}

uint64_t GdiDisc::total_bytes() const {
  const uint64_t f1 =
      (static_cast<uint64_t>(data_lba_) + data_sectors_) * kSectorSize;
  if (!has_appended_) return f1;
  const uint64_t end = (appended_lba_ + appended_sectors_) * kSectorSize;
  return std::max(f1, end);
}

GdiExtractResult gdi_extract(const std::string& gdi_path,
                             const std::string& out_dir,
                             const GdiExtractOptions& options) {
  GdiDisc disc = GdiDisc::open(gdi_path);
  Iso9660 iso([&disc](uint64_t lba, uint32_t count) {
    return disc.read_sectors(lba, count);
  });

  const auto entries = iso.all_entries();

  std::vector<const Iso9660::TreeEntry*> files;
  GdiExtractResult result;
  for (const auto& entry : entries) {
    if (entry.record.is_dir()) {
      ++result.directories;
    } else {
      files.push_back(&entry);
    }
  }
  std::stable_sort(files.begin(), files.end(),
                   [](const Iso9660::TreeEntry* a, const Iso9660::TreeEntry* b) {
                     return a->record.ex_loc < b->record.ex_loc;
                   });

  const fs::path root = from_utf8(out_dir);
  std::error_code ec;
  fs::create_directories(root, ec);

  for (const auto* file : files) {
    std::string relative = file->path;
    if (!relative.empty() && relative.front() == '/') relative.erase(0, 1);
    const fs::path target = root / from_utf8(relative);
    fs::create_directories(target.parent_path(), ec);
    std::ofstream out(target, std::ios::binary | std::ios::trunc);
    if (!out) throw std::runtime_error("Cannot write " + to_utf8(target));
    const uint64_t offset =
        static_cast<uint64_t>(file->record.ex_loc) * kSectorSize;
    uint64_t remaining = file->record.ex_len;
    uint64_t done = 0;
    while (remaining > 0) {
      const uint64_t wanted = std::min(kStreamChunk, remaining);
      const std::vector<uint8_t> chunk =
          disc.read_bytes(offset + done, wanted);
      if (chunk.empty()) break;
      out.write(reinterpret_cast<const char*>(chunk.data()),
                static_cast<std::streamsize>(chunk.size()));
      done += chunk.size();
      remaining -= chunk.size();
      if (chunk.size() < wanted) break;
    }
    if (!out) throw std::runtime_error("Cannot write " + to_utf8(target));
    apply_timestamp(target, file->record.datetime);
    ++result.files;
    result.bytes += done;
  }

  if (options.bootsector) {
    const std::vector<uint8_t> ipbin = extract_ipbin_from_gdi(gdi_path);
    const fs::path target = root / "IP.BIN";
    if (!write_file(target, ipbin)) {
      throw std::runtime_error("Cannot write " + to_utf8(target));
    }
  }

  if (options.sorttxt) {
    GdiSorttxtOptions sort_options;
    const std::string text = gdi_build_sorttxt(gdi_path, sort_options);
    const fs::path target = root / "sorttxt.txt";
    std::ofstream out(target, std::ios::binary | std::ios::trunc);
    if (!out) throw std::runtime_error("Cannot write " + to_utf8(target));
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
  }

  return result;
}

}  // namespace dctool
