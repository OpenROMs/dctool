#include "gdi_shrink.h"

#include <algorithm>
#include <cstddef>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

#include "common.h"
#include "gdi_extract.h"
#include "iso9660_reader.h"
#include "miniz.h"

namespace dctool {
namespace {

constexpr uint32_t kSectorSize = 2048;
constexpr uint64_t kStreamChunk = 1u << 20;

uint64_t fnv1a(const std::vector<uint8_t>& data, uint64_t hash = 1469598103934665603ull) {
  for (uint8_t byte : data) {
    hash ^= byte;
    hash *= 1099511628211ull;
  }
  return hash;
}

void write_disc_range(const GdiDisc& disc, uint64_t offset, uint64_t length,
                      const fs::path& path) {
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  if (!out) throw std::runtime_error("Cannot write " + to_utf8(path));
  uint64_t done = 0;
  while (done < length) {
    const uint64_t wanted = std::min(kStreamChunk, length - done);
    const std::vector<uint8_t> chunk = disc.read_bytes(offset + done, wanted);
    if (chunk.empty()) break;
    out.write(reinterpret_cast<const char*>(chunk.data()),
              static_cast<std::streamsize>(chunk.size()));
    done += chunk.size();
    if (chunk.size() < wanted) break;
  }
  if (!out) throw std::runtime_error("Cannot write " + to_utf8(path));
}

uint64_t hash_disc_range(const GdiDisc& disc, uint64_t offset, uint64_t length) {
  uint64_t hash = 1469598103934665603ull;
  uint64_t done = 0;
  while (done < length) {
    const uint64_t wanted = std::min(kStreamChunk, length - done);
    const std::vector<uint8_t> chunk = disc.read_bytes(offset + done, wanted);
    if (chunk.empty()) break;
    hash = fnv1a(chunk, hash);
    done += chunk.size();
    if (chunk.size() < wanted) break;
  }
  return hash;
}

// Compressed twice with zlib then base64, exactly as embedded in gditools.py.
constexpr const char* kDummyDataBase64 =
    "eNqruPX29um8yw4iDBc8b7qI7maKNUpyFV8iHO41ZelTn+DpFo6FShP5H27/"
    "sekf8xFdRkfvyI8BFu7bju8r/jvJTersCT5GBvzgRejlKW17DdaLz/7+8fmy2ctu2gXt33/"
    "v+Psu93e7o3eZfvn98IdeSc2ntb8qt1eK+r3v83Per/3r4eGLk5efj7sn8/Z8/5/QzXtW3"
    "E69O2WzTLl1oZHU0s+rT5vFXft8J+92aV7S1lNPq3Z2rV+92WKOj16SXM702Udzos59t"
    "rOoC15i0nW9uXxnzNbTR39+XbB23auf60LP5RXveqWXLrP65avcvX2vY8zq/5R2m8gsV"
    "4rl6U76rqN59w73EvmWakmpt//9lh+2f3x5+j95oCcsYvbetix7XA9ivvlY/2LfemOwv"
    "9nfXP9/w3bOR6WaswblDKOAWHAg/7tkxo8DNwGBZqUF";

std::vector<uint8_t> base64_decode(const std::string& input) {
  auto value = [](char c) -> int {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
  };
  std::vector<uint8_t> out;
  uint32_t buffer = 0;
  int bits = 0;
  for (char c : input) {
    if (c == '=' || c == '\n' || c == '\r' || c == ' ') continue;
    const int v = value(c);
    if (v < 0) continue;
    buffer = (buffer << 6) | static_cast<uint32_t>(v);
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      out.push_back(static_cast<uint8_t>((buffer >> bits) & 0xFF));
    }
  }
  return out;
}

std::vector<uint8_t> inflate_zlib(const std::vector<uint8_t>& input) {
  size_t out_len = 0;
  void* buffer = tinfl_decompress_mem_to_heap(input.data(), input.size(),
                                              &out_len,
                                              TINFL_FLAG_PARSE_ZLIB_HEADER);
  if (buffer == nullptr) {
    throw std::runtime_error("Failed to inflate embedded dummy data track.");
  }
  std::vector<uint8_t> out(static_cast<uint8_t*>(buffer),
                           static_cast<uint8_t*>(buffer) + out_len);
  mz_free(buffer);
  return out;
}

std::string replace_all(std::string value, const std::string& from,
                        const std::string& to) {
  if (from.empty()) return value;
  size_t pos = 0;
  while ((pos = value.find(from, pos)) != std::string::npos) {
    value.replace(pos, from.size(), to);
    pos += to.size();
  }
  return value;
}

void backup_one(const fs::path& file) {
  const fs::path backup = file.string() + ".bak";
  std::error_code ec;
  if (!fs::exists(file, ec)) return;
  if (fs::exists(backup, ec)) return;  // never overwrite an existing backup
  fs::rename(file, backup, ec);
  if (ec) {
    fs::copy_file(file, backup, fs::copy_options::overwrite_existing, ec);
    if (ec) throw std::runtime_error("Cannot back up " + to_utf8(file));
    fs::remove(file, ec);
  }
}

const Iso9660::TreeEntry* pick_last_file(
    const std::vector<Iso9660::TreeEntry>& entries) {
  const Iso9660::TreeEntry* best = nullptr;
  for (const auto& entry : entries) {
    if (entry.record.is_dir()) continue;
    if (best == nullptr || entry.record.ex_loc > best->record.ex_loc) {
      best = &entry;
    }
  }
  return best;
}

// Half-open sector range [first, last).
struct SectorSpan {
  uint64_t first = 0;
  uint64_t last = 0;
};

std::vector<SectorSpan> merge_spans(std::vector<SectorSpan> spans) {
  std::sort(spans.begin(), spans.end(),
            [](const SectorSpan& a, const SectorSpan& b) {
              return a.first < b.first;
            });
  std::vector<SectorSpan> merged;
  for (const auto& span : spans) {
    if (span.last <= span.first) continue;
    if (!merged.empty() && span.first <= merged.back().last) {
      merged.back().last = std::max(merged.back().last, span.last);
    } else {
      merged.push_back(span);
    }
  }
  return merged;
}

bool span_contains(const std::vector<SectorSpan>& spans, uint64_t sector) {
  const auto it = std::upper_bound(
      spans.begin(), spans.end(), sector,
      [](uint64_t value, const SectorSpan& span) {
        return value < span.first;
      });
  return it != spans.begin() && sector < std::prev(it)->last;
}

bool spans_intersect(const std::vector<SectorSpan>& spans, uint64_t first,
                     uint64_t last) {
  const auto it = std::lower_bound(
      spans.begin(), spans.end(), first,
      [](const SectorSpan& span, uint64_t value) {
        return span.last <= value;
      });
  return it != spans.end() && it->first < last;
}

uint64_t extent_sectors(uint32_t bytes) {
  return (static_cast<uint64_t>(bytes) + kSectorSize - 1) / kSectorSize;
}

uint64_t track_sectors(const GdiTrack& track) {
  const uint64_t sector_size =
      track.sector_size > 0 ? static_cast<uint64_t>(track.sector_size)
                            : kSectorSize;
  return static_cast<uint64_t>(track.filesize) / sector_size;
}

// Every sector the shrink must keep: the extent of each file and directory in
// the ISO9660 tree, plus every track that is copied through untouched (the
// high-density audio tracks and any intermediate data track). Marking whole
// tracks keeps a blank run from swallowing sectors that belong to a track the
// output still declares.
std::vector<SectorSpan> reserved_spans(
    const std::vector<Iso9660::TreeEntry>& entries,
    const std::vector<GdiTrack>& tracks, size_t data_index) {
  std::vector<SectorSpan> spans;
  spans.reserve(entries.size() + tracks.size());
  for (const auto& entry : entries) {
    const uint64_t start = entry.record.ex_loc;
    spans.push_back({start, start + extent_sectors(entry.record.ex_len)});
  }
  for (size_t index = 0; index < tracks.size(); ++index) {
    if (index == data_index) continue;
    const uint64_t start = static_cast<uint64_t>(tracks[index].lba);
    spans.push_back({start, start + track_sectors(tracks[index])});
  }
  return merge_spans(std::move(spans));
}

bool is_zero(const std::vector<uint8_t>& data) {
  return std::all_of(data.begin(), data.end(),
                     [](uint8_t byte) { return byte == 0; });
}

struct BlankRun {
  uint64_t first = 0;  // first dropped sector
  uint64_t last = 0;   // first sector that has to be kept
};

// Finds the widest run of genuinely blank sectors in [begin, end) and returns
// its edges. A sector counts as occupied when the ISO9660 tree points at it,
// when a copied-through track owns it, or when its payload holds any non-zero
// byte, so a returned run can be dropped without losing data.
BlankRun widest_blank_run(const GdiDisc& disc,
                          const std::vector<SectorSpan>& reserved,
                          uint64_t begin, uint64_t end) {
  BlankRun best{begin, std::max(begin, end)};
  if (begin == 0 || end <= begin) return best;

  // Seeded with the last metadata sector so every run starts right after an
  // occupied one; `end` closes the final run.
  std::vector<uint64_t> occupied;
  occupied.push_back(begin - 1);

  constexpr uint64_t kScanBlock = 512;
  for (uint64_t sector = begin; sector < end; sector += kScanBlock) {
    const uint64_t count = std::min<uint64_t>(kScanBlock, end - sector);
    const std::vector<uint8_t> block =
        disc.read_sectors(sector, static_cast<uint32_t>(count));
    if (is_zero(block) && !spans_intersect(reserved, sector, sector + count)) {
      continue;
    }
    for (uint64_t index = 0; index < count; ++index) {
      const uint64_t current = sector + index;
      const auto payload = block.begin() +
                           static_cast<std::ptrdiff_t>(index * kSectorSize);
      const bool blank = std::all_of(payload, payload + kSectorSize,
                                     [](uint8_t byte) { return byte == 0; });
      if (!blank || span_contains(reserved, current)) {
        occupied.push_back(current);
      }
    }
  }
  occupied.push_back(end);

  uint64_t widest = 0;
  for (size_t index = 0; index + 1 < occupied.size(); ++index) {
    const uint64_t gap = occupied[index + 1] - occupied[index] - 1;
    if (gap > widest) {
      widest = gap;
      best = {occupied[index] + 1, occupied[index + 1]};
    }
  }
  return best;
}

// Confirms a rewritten dump still resolves the whole filesystem: same paths,
// every extent inside a data track, and the last file byte-identical.
void verify_output(const std::string& output_gdi,
                   const std::vector<Iso9660::TreeEntry>& entries,
                   const Iso9660::TreeEntry* last_file, uint64_t last_hash) {
  GdiDisc check = GdiDisc::open(output_gdi);
  Iso9660 check_iso([&check](uint64_t lba, uint32_t count) {
    return check.read_sectors(lba, count);
  });
  const auto check_entries = check_iso.all_entries();

  std::vector<std::string> wanted_paths;
  std::vector<std::string> found_paths;
  wanted_paths.reserve(entries.size());
  found_paths.reserve(check_entries.size());
  for (const auto& entry : entries) wanted_paths.push_back(entry.path);
  for (const auto& entry : check_entries) found_paths.push_back(entry.path);
  std::sort(wanted_paths.begin(), wanted_paths.end());
  std::sort(found_paths.begin(), found_paths.end());
  if (wanted_paths != found_paths) {
    throw std::runtime_error(
        "Shrunk GDI lost filesystem entries; the dump was not shrunk.");
  }

  const uint64_t data_begin = static_cast<uint64_t>(check.data_lba());
  const uint64_t data_end = data_begin + check.data_sectors();
  const uint64_t appended_begin = check.appended_lba();
  const uint64_t appended_end = appended_begin + check.appended_sectors();
  for (const auto& entry : check_entries) {
    const uint64_t start = entry.record.ex_loc;
    const uint64_t stop = start + extent_sectors(entry.record.ex_len);
    const bool in_data = start >= data_begin && stop <= data_end;
    const bool in_appended = check.has_appended_track() &&
                             start >= appended_begin && stop <= appended_end;
    if (!in_data && !in_appended) {
      throw std::runtime_error("Shrunk GDI dropped the data of " + entry.path +
                               "; the dump was not shrunk.");
    }
  }

  const Iso9660::TreeEntry* check_last = pick_last_file(check_entries);
  if (check_last == nullptr) {
    throw std::runtime_error(
        "Shrunk GDI has no files; the dump was not shrunk.");
  }
  if (last_file == nullptr ||
      last_hash != hash_disc_range(
                       check,
                       static_cast<uint64_t>(check_last->record.ex_loc) *
                           kSectorSize,
                       check_last->record.ex_len)) {
    throw std::runtime_error("Shrunk GDI failed verification; the dump was "
                             "not shrunk.");
  }
}

}  // namespace

std::vector<uint8_t> dummy_audio_track() {
  return std::vector<uint8_t>(static_cast<size_t>(300) * 2352, 0);
}

std::vector<uint8_t> dummy_data_track() {
  const std::vector<uint8_t> once =
      inflate_zlib(base64_decode(kDummyDataBase64));
  return inflate_zlib(once);
}

std::string gen_new_gdifile(const std::vector<GdiTrack>& tracks) {
  std::string out = std::to_string(tracks.size()) + "\n";
  for (const auto& track : tracks) {
    const int type = track.track_type == 4 ? 4 : 0;
    out += std::to_string(track.number);
    out += ' ';
    out += std::to_string(track.lba);
    out += ' ';
    out += std::to_string(type);
    out += ' ';
    out += std::to_string(track.sector_size);
    out += ' ';
    out += basename(from_utf8(track.filename));
    out += " 0\n";
  }
  return out;
}

uint64_t gdi_total_dumpsize(const std::string& gdi_path) {
  uint64_t total = path_size(from_utf8(gdi_path));
  for (const auto& track : parse_gdi(gdi_path)) {
    total += static_cast<uint64_t>(track.filesize);
  }
  return total;
}

GdiShrinkResult gdi_shrink(const std::string& gdi_path,
                           const GdiShrinkOptions& options) {
  const fs::path gdi_abs = fs::absolute(from_utf8(gdi_path));
  const fs::path basedir = fs::weakly_canonical(gdi_abs).parent_path();
  const std::string gdi_name = gdi_abs.filename().string();
  const uint64_t input_size = gdi_total_dumpsize(to_utf8(gdi_abs));

  fs::path odir = options.out_dir.empty()
                      ? basedir
                      : fs::absolute(from_utf8(options.out_dir));
  std::error_code ec;
  fs::create_directories(odir, ec);
  const bool in_place = fs::weakly_canonical(odir) == basedir;

  std::vector<GdiTrack> itracks = parse_gdi(to_utf8(gdi_abs));
  const size_t numtracks = itracks.size();
  if (numtracks < 3) {
    throw std::runtime_error("GDI needs at least 3 tracks to shrink.");
  }

  GdiDisc disc = GdiDisc::open(to_utf8(gdi_abs));
  Iso9660 iso([&disc](uint64_t lba, uint32_t count) {
    return disc.read_sectors(lba, count);
  });
  const auto entries = iso.all_entries();
  const uint64_t last_toc_sector = iso.last_toc_sector();

  // Sanity reference: the file with the highest LBA (last on disc).
  const Iso9660::TreeEntry* sanity_entry = pick_last_file(entries);
  if (sanity_entry == nullptr) {
    throw std::runtime_error("GDI filesystem has no files to verify.");
  }
  const uint64_t sanity_hash = hash_disc_range(
      disc, static_cast<uint64_t>(sanity_entry->record.ex_loc) * kSectorSize,
      sanity_entry->record.ex_len);

  // Locate the high-density data track (the one at LBA 45000).
  size_t data_index = 0;
  for (size_t index = 0; index < numtracks; ++index) {
    if (itracks[index].lba == 45000) {
      data_index = index;
      break;
    }
  }
  const uint64_t data_lba = static_cast<uint64_t>(itracks[data_index].lba);
  const uint64_t last_track_lba = static_cast<uint64_t>(itracks.back().lba);

  // Files are not necessarily in the last track: Windows CE discs keep the game
  // data in track03 and only the kernel in a later data track. Scan for the
  // widest blank run instead of assuming the padding sits before the last
  // track's LBA, and never drop a sector an extent or a copied track owns.
  const std::vector<SectorSpan> reserved =
      reserved_spans(entries, itracks, data_index);
  uint64_t scan_end = last_track_lba;
  if (numtracks == 3) {
    // A single high-density track splits in two at the first file, exactly like
    // gditools' gdishrink().
    scan_end = data_lba;
    for (const auto& entry : entries) {
      if (entry.record.ex_loc >= data_lba) {
        scan_end = std::min<uint64_t>(scan_end, entry.record.ex_loc);
      }
    }
  }
  const BlankRun run =
      widest_blank_run(disc, reserved, last_toc_sector, scan_end);
  const uint64_t first_blank_sector = std::max(run.first, last_toc_sector);
  const uint64_t first_file_sector = std::max(run.last, first_blank_sector);
  if (numtracks > 3 && first_file_sector > last_track_lba) {
    throw std::runtime_error("Cannot determine the first file sector.");
  }
  if (options.verbose && first_file_sector < last_track_lba &&
      spans_intersect(reserved, first_file_sector, last_track_lba)) {
    // The moved data track now covers the LBA range of a track that keeps its
    // own LBA, which is what GD MENU Card Manager produces when the padding
    // precedes the high-density audio tracks. The files stay readable because
    // their extents sit below the first kept track.
    std::cerr << "dctool: note: the rebuilt data track starts at LBA "
              << first_file_sector
              << " and reaches across later tracks that keep their original "
                 "LBA; those tracks stay separate files.\n";
  }

  std::vector<GdiTrack> otracks = itracks;
  for (auto& track : otracks) {
    const fs::path relative =
        fs::relative(from_utf8(track.filename), basedir, ec);
    track.filename = to_utf8(odir / relative);
  }
  auto set_iso = [](GdiTrack& track) {
    track.sector_size = 2048;
    track.filename = replace_all(track.filename, ".bin", ".iso");
  };
  set_iso(otracks[0]);
  set_iso(otracks[data_index]);
  set_iso(otracks.back());
  if (numtracks == 3) {
    GdiTrack appended;
    appended.number = 4;
    appended.lba = static_cast<int>(first_file_sector);
    appended.sector_size = 2048;
    appended.track_type = 4;
    appended.filename = to_utf8(odir / "track04.iso");
    otracks.push_back(appended);
  } else {
    otracks.back().lba = static_cast<int>(first_file_sector);
  }

  // Backup everything we are about to touch when shrinking in place.
  std::vector<size_t> backup_indices;
  if (in_place && options.backup) {
    backup_indices = {0, 1, 2};
    if (numtracks > 3) backup_indices.push_back(numtracks - 1);
    backup_one(gdi_abs);
    for (size_t index : backup_indices) {
      backup_one(from_utf8(itracks[index].filename));
    }
  }
  std::vector<GdiTrack> read_tracks = itracks;
  for (size_t index : backup_indices) {
    read_tracks[index].filename += ".bak";
  }
  GdiDisc read_disc = GdiDisc::from_tracks(read_tracks);

  // Track03: the TOC metadata plus every sector up to the blank run the shrink
  // drops, so files that live before the last data track keep their LBA.
  const uint64_t toc_begin =
      static_cast<uint64_t>(otracks[data_index].lba) * kSectorSize;
  const uint64_t toc_end = first_blank_sector * kSectorSize;
  if (toc_end < toc_begin) {
    throw std::runtime_error("Invalid TOC layout: last sector before track03.");
  }
  write_disc_range(read_disc, toc_begin, toc_end - toc_begin,
                   from_utf8(otracks[data_index].filename));

  // Last track: everything from the first file sector to the end.
  const uint64_t data_begin = first_file_sector * kSectorSize;
  const uint64_t disc_bytes = read_disc.total_bytes();
  const uint64_t data_length =
      disc_bytes > data_begin ? disc_bytes - data_begin : 0;
  write_disc_range(read_disc, data_begin, data_length,
                   from_utf8(otracks.back().filename));

  // Dummy low-density tracks.
  if (!write_file(from_utf8(otracks[0].filename), dummy_data_track())) {
    throw std::runtime_error("Cannot write " + otracks[0].filename);
  }
  if (!write_file(from_utf8(otracks[1].filename), dummy_audio_track())) {
    throw std::runtime_error("Cannot write " + otracks[1].filename);
  }

  // Copy any second-session audio tracks that sit between track03 and the
  // final data track.
  if (numtracks > 3) {
    for (size_t i = 3; i + 1 < otracks.size(); ++i) {
      const fs::path target = from_utf8(otracks[i].filename);
      if (!fs::exists(target, ec)) {
        fs::copy_file(from_utf8(itracks[i].filename), target,
                      fs::copy_options::overwrite_existing, ec);
        if (ec) throw std::runtime_error("Cannot copy " + otracks[i].filename);
      }
    }
  }

  const fs::path output_gdi = odir / gdi_name;
  {
    const std::string text = gen_new_gdifile(otracks);
    std::ofstream out(output_gdi, std::ios::binary | std::ios::trunc);
    if (!out) throw std::runtime_error("Cannot write " + to_utf8(output_gdi));
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
  }

  // Verify the rewritten dump still resolves every file of the original tree.
  verify_output(to_utf8(output_gdi), entries, sanity_entry, sanity_hash);

  if (in_place && options.backup && options.erase_backup) {
    fs::remove(gdi_abs.string() + ".bak", ec);
    for (size_t index : backup_indices) {
      fs::remove(itracks[index].filename + ".bak", ec);
    }
  }

  GdiShrinkResult result;
  result.input_size = input_size;
  result.output_size = gdi_total_dumpsize(to_utf8(output_gdi));
  result.output_gdi = to_utf8(output_gdi);
  result.first_blank_sector = first_blank_sector;
  result.first_file_sector = first_file_sector;
  result.last_toc_sector = last_toc_sector;
  return result;
}

}  // namespace dctool
