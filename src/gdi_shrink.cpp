#include "gdi_shrink.h"

#include <algorithm>
#include <fstream>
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

  // Locate the first file sector at or beyond the last track's LBA.
  std::vector<const Iso9660::TreeEntry*> files;
  for (const auto& entry : entries) {
    if (!entry.record.is_dir()) files.push_back(&entry);
  }
  std::stable_sort(files.begin(), files.end(),
                   [](const Iso9660::TreeEntry* a, const Iso9660::TreeEntry* b) {
                     return a->record.ex_loc > b->record.ex_loc;
                   });
  const uint64_t last_track_lba =
      static_cast<uint64_t>(itracks.back().lba);
  int64_t cursor = static_cast<int64_t>(files.size()) - 1;
  uint64_t first_file_sector = files[static_cast<size_t>(cursor)]->record.ex_loc;
  while (first_file_sector < last_track_lba) {
    --cursor;
    if (cursor < 0) {
      throw std::runtime_error("Cannot determine the first file sector.");
    }
    first_file_sector = files[static_cast<size_t>(cursor)]->record.ex_loc;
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
  set_iso(otracks[2]);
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

  // Track03: TOC metadata from LBA 45000 up to the last TOC sector.
  const uint64_t toc_begin =
      static_cast<uint64_t>(otracks[2].lba) * kSectorSize;
  const uint64_t toc_end = last_toc_sector * kSectorSize;
  if (toc_end < toc_begin) {
    throw std::runtime_error("Invalid TOC layout: last sector before track03.");
  }
  write_disc_range(read_disc, toc_begin, toc_end - toc_begin,
                   from_utf8(otracks[2].filename));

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

  // Verify the rewritten dump still exposes the same final file.
  {
    GdiDisc check = GdiDisc::open(to_utf8(output_gdi));
    Iso9660 check_iso([&check](uint64_t lba, uint32_t count) {
      return check.read_sectors(lba, count);
    });
    const auto check_entries = check_iso.all_entries();
    const Iso9660::TreeEntry* check_entry = pick_last_file(check_entries);
    if (check_entry == nullptr) {
      throw std::runtime_error(
          "Filesystem of the shrinked gdi is inconsistent. Cleaning skipped.");
    }
    const uint64_t check_hash = hash_disc_range(
        check, static_cast<uint64_t>(check_entry->record.ex_loc) * kSectorSize,
        check_entry->record.ex_len);
    if (sanity_hash != check_hash) {
      throw std::runtime_error(
          "Filesystem of the shrinked gdi is inconsistent. Cleaning skipped.");
    }
  }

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
  result.first_file_sector = first_file_sector;
  result.last_toc_sector = last_toc_sector;
  return result;
}

}  // namespace dctool
