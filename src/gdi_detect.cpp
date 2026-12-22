#include "gdi_detect.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <set>
#include <stack>
#include <vector>

#include "common.h"
#include "gdi_reader.h"

namespace dctool {
namespace {

constexpr uint32_t kLogicalSector = 2048;
constexpr uint32_t kRawPayloadOffset = 16;
constexpr uint64_t kDirectoryReadCap = 4 * 1024 * 1024;

struct Span {
  uint64_t lba = 0;
  uint64_t sectors = 0;
  int sector_size = 0;
  std::string path;
};

uint32_t le32(const std::vector<uint8_t>& data, size_t offset) {
  if (offset + 4 > data.size()) return 0;
  return static_cast<uint32_t>(data[offset]) |
         static_cast<uint32_t>(data[offset + 1]) << 8 |
         static_cast<uint32_t>(data[offset + 2]) << 16 |
         static_cast<uint32_t>(data[offset + 3]) << 24;
}

bool read_user_sector(const std::vector<Span>& spans, uint64_t lba,
                      std::array<uint8_t, kLogicalSector>& out) {
  for (const auto& span : spans) {
    if (lba < span.lba || lba >= span.lba + span.sectors) continue;
    const uint64_t sector = lba - span.lba;
    const uint64_t offset =
        span.sector_size == static_cast<int>(kLogicalSector)
            ? sector * kLogicalSector
            : sector * static_cast<uint64_t>(span.sector_size) + kRawPayloadOffset;
    std::ifstream in(from_utf8(span.path), std::ios::binary);
    if (!in) return false;
    in.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
    in.read(reinterpret_cast<char*>(out.data()),
            static_cast<std::streamsize>(out.size()));
    return in.gcount() == static_cast<std::streamsize>(out.size());
  }
  return false;
}

std::vector<uint8_t> read_user_bytes(const std::vector<Span>& spans,
                                     uint64_t lba, uint64_t length) {
  if (length == 0 || length > kDirectoryReadCap) return {};
  std::vector<uint8_t> data(static_cast<size_t>(length), 0);
  uint64_t done = 0;
  while (done < length) {
    std::array<uint8_t, kLogicalSector> sector{};
    if (!read_user_sector(spans, lba + done / kLogicalSector, sector)) {
      return {};
    }
    const uint64_t intra = done % kLogicalSector;
    const uint64_t take = std::min<uint64_t>(kLogicalSector - intra,
                                             length - done);
    std::memcpy(data.data() + done, sector.data() + intra,
                static_cast<size_t>(take));
    done += take;
  }
  return data;
}

bool is_legacy_redump(const std::vector<GdiTrack>& tracks) {
  if (tracks.size() < 2) return false;
  const GdiTrack& first = tracks[0];
  const GdiTrack& second = tracks[1];
  if (first.number != 1 || second.number != 2 || first.sector_size <= 0) {
    return false;
  }
  const uint64_t sectors =
      path_size(from_utf8(first.filename)) /
      static_cast<uint64_t>(first.sector_size);
  return static_cast<uint64_t>(second.lba) == sectors;
}

bool is_conversion(const std::vector<GdiTrack>& tracks) {
  std::vector<Span> spans;
  for (const auto& track : tracks) {
    if (track.number < 3 || track.track_type != 4) continue;
    if (track.sector_size < static_cast<int>(kLogicalSector)) return false;
    const uint64_t size = path_size(from_utf8(track.filename));
    if (size == 0) return false;
    spans.push_back({static_cast<uint64_t>(track.lba),
                     size / static_cast<uint64_t>(track.sector_size),
                     track.sector_size, track.filename});
  }
  if (spans.empty()) return false;

  const uint64_t base_lba = spans.front().lba;
  uint64_t hd_data_sectors = 0;
  for (const auto& span : spans) hd_data_sectors += span.sectors;

  const std::vector<uint8_t> pvd =
      read_user_bytes(spans, base_lba + 16, kLogicalSector);
  if (pvd.size() < kLogicalSector || pvd[0] != 0x01 ||
      std::memcmp(pvd.data() + 1, "CD001", 5) != 0) {
    return false;
  }

  const uint64_t volume_space = le32(pvd, 80);
  const uint64_t volume_end = base_lba + volume_space;
  const uint64_t root_extent = le32(pvd, 158);
  const uint64_t root_bytes = le32(pvd, 166);

  bool any_outside_volume = false;
  std::stack<std::pair<uint64_t, uint64_t>> pending;
  pending.push({root_extent, root_bytes});
  std::set<uint64_t> visited;

  while (!pending.empty() && visited.size() <= 5000) {
    const auto [extent, bytes] = pending.top();
    pending.pop();
    if (!visited.insert(extent).second) continue;

    const std::vector<uint8_t> data =
        read_user_bytes(spans, extent, std::min<uint64_t>(bytes, kDirectoryReadCap));
    if (data.empty()) continue;

    size_t offset = 0;
    while (offset < data.size()) {
      const uint8_t record_length = data[offset];
      if (record_length == 0) {
        offset = (offset / kLogicalSector + 1) * kLogicalSector;
        continue;
      }
      if (record_length < 34 || offset + record_length > data.size()) break;

      const uint64_t rec_extent = le32(data, offset + 2);
      const uint64_t rec_bytes = le32(data, offset + 10);
      const uint8_t flags = data[offset + 25];
      const uint8_t name_length = data[offset + 32];
      const bool self_or_parent =
          name_length == 1 && (data[offset + 33] == 0x00 ||
                               data[offset + 33] == 0x01);
      offset += record_length;
      if (self_or_parent || rec_bytes == 0) continue;

      if ((flags & 0x02) != 0) {
        pending.push({rec_extent, rec_bytes});
        continue;
      }

      const uint64_t rec_sectors =
          (rec_bytes + kLogicalSector - 1) / kLogicalSector;
      if (rec_extent < base_lba || rec_extent + rec_sectors > volume_end) {
        any_outside_volume = true;
      }
    }
  }

  return any_outside_volume && volume_space * 10 < hd_data_sectors;
}

}  // namespace

GdiFormat detect_gdi_format(const std::string& gdi_path) {
  GdiFormat result;
  const std::vector<GdiTrack> tracks = parse_gdi(gdi_path);
  if (tracks.size() < 3) return result;

  if (is_legacy_redump(tracks)) {
    result.legacy_redump = true;
    result.reason =
        "This disc image is in Redump's old short-lived GDI format. Use a "
        "modern Redump CUE/BIN or TOSEC GDI image instead.";
    return result;
  }
  if (is_conversion(tracks)) {
    result.conversion = true;
    result.reason =
        "This disc image appears to be an Atomiswave or NAOMI conversion. "
        "Patching is not supported for these discs.";
  }
  return result;
}

}  // namespace dctool
