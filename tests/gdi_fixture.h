#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#include "test_util.h"

// Builds a small, self-consistent Dreamcast-style GDI: three tracks where the
// high-density data track starts at LBA 45000 and holds an ISO9660 volume at
// absolute LBAs (PVD at 45016, path table at 45018, a directory tree, and a
// handful of files). No real disc image is required.
namespace gdifix {

namespace fs = std::filesystem;

constexpr uint32_t kDataLba = 45000;
constexpr uint32_t kPvdSector = 16;
constexpr uint32_t kTermSector = 17;
constexpr uint32_t kPathTableSector = 18;
constexpr uint32_t kRootSector = 19;
constexpr uint32_t kSubdirSector = 20;
constexpr uint32_t kReadmeSector = 21;
constexpr uint32_t kHelloSector = 22;
constexpr uint32_t kSubFileSector = 23;
constexpr uint32_t kTrackSectors = 24;
constexpr uint32_t kSectorSize = 2048;

struct Fixture {
  fs::path dir;
  std::string gdi_path;
  std::string readme;
  std::string hello;
  std::string subfile;
  std::vector<uint8_t> ipbin;
  std::vector<uint8_t> track03;
  uint32_t track01_sectors = 1;
  uint32_t track02_sectors = 1;
};

inline void put_le16(std::vector<uint8_t>& b, size_t& p, uint16_t v) {
  b[p++] = static_cast<uint8_t>(v & 0xFF);
  b[p++] = static_cast<uint8_t>((v >> 8) & 0xFF);
}
inline void put_be16(std::vector<uint8_t>& b, size_t& p, uint16_t v) {
  b[p++] = static_cast<uint8_t>((v >> 8) & 0xFF);
  b[p++] = static_cast<uint8_t>(v & 0xFF);
}
inline void put_le32(std::vector<uint8_t>& b, size_t& p, uint32_t v) {
  for (int i = 0; i < 4; ++i) b[p++] = static_cast<uint8_t>((v >> (8 * i)) & 0xFF);
}
inline void put_be32(std::vector<uint8_t>& b, size_t& p, uint32_t v) {
  for (int i = 3; i >= 0; --i) b[p++] = static_cast<uint8_t>((v >> (8 * i)) & 0xFF);
}
inline void put_both16(std::vector<uint8_t>& b, size_t& p, uint16_t v) {
  put_le16(b, p, v);
  put_be16(b, p, v);
}
inline void put_both32(std::vector<uint8_t>& b, size_t& p, uint32_t v) {
  put_le32(b, p, v);
  put_be32(b, p, v);
}

inline std::vector<uint8_t> make_record(const std::string& raw_name,
                                        uint32_t lba, uint32_t length,
                                        uint8_t flags) {
  const uint8_t name_len = static_cast<uint8_t>(raw_name.size());
  const size_t total = 33 + name_len + (name_len % 2 == 0 ? 1 : 0);
  std::vector<uint8_t> r(total, 0);
  size_t p = 0;
  r[p++] = static_cast<uint8_t>(total);
  r[p++] = 0;
  put_both32(r, p, lba);
  put_both32(r, p, length);
  r[p++] = 124;  // year - 1900 (2024)
  r[p++] = 1;
  r[p++] = 1;
  r[p++] = 0;
  r[p++] = 0;
  r[p++] = 0;
  r[p++] = 0;
  r[p++] = flags;
  r[p++] = 0;
  r[p++] = 0;
  put_both16(r, p, 1);
  r[p++] = name_len;
  std::memcpy(r.data() + p, raw_name.data(), name_len);
  p += name_len;
  if (name_len % 2 == 0) r[p++] = 0;
  return r;
}

inline std::vector<uint8_t> build_pvd(uint32_t volume_sectors,
                                      uint32_t path_table_size,
                                      uint32_t path_table_lba,
                                      const std::vector<uint8_t>& root_record) {
  std::vector<uint8_t> pvd(kSectorSize, 0);
  size_t p = 0;
  pvd[p++] = 1;
  std::memcpy(pvd.data() + p, "CD001", 5);
  p += 5;
  pvd[p++] = 1;
  pvd[p++] = 0;
  std::memset(pvd.data() + p, ' ', 32);
  p += 32;
  std::memset(pvd.data() + p, ' ', 32);
  std::memcpy(pvd.data() + p, "TESTDISC", 8);
  p += 32;
  p += 8;
  put_both32(pvd, p, volume_sectors);
  p += 32;
  put_both16(pvd, p, 1);
  put_both16(pvd, p, 1);
  put_both16(pvd, p, kSectorSize);
  put_both32(pvd, p, path_table_size);
  put_le32(pvd, p, path_table_lba);
  put_le32(pvd, p, 0);
  put_be32(pvd, p, path_table_lba);
  put_be32(pvd, p, 0);
  std::memcpy(pvd.data() + p, root_record.data(), root_record.size());
  p += root_record.size();
  // Remaining identifiers/timestamps stay zeroed; only file_structure_version
  // at byte 881 matters to the parser.
  pvd[881] = 1;
  return pvd;
}

inline Fixture make(const fs::path& dir, uint32_t track01_sectors = 1,
                    uint32_t track02_sectors = 1,
                    uint32_t volume_sectors = kTrackSectors) {
  Fixture fx;
  fx.dir = dir;
  fx.track01_sectors = track01_sectors;
  fx.track02_sectors = track02_sectors;
  fs::create_directories(dir);

  fx.readme = std::string(100, 'R');
  fx.hello = std::string(50, 'H');
  fx.subfile = std::string(30, 'F');

  fx.ipbin.assign(kSectorSize, 0x20);
  std::memcpy(fx.ipbin.data(), "SEGA SEGAKATANA", 15);

  // Directory records.
  const auto root_self = make_record(std::string(1, '\0'), kDataLba + kRootSector, kSectorSize, 2);
  const auto root_parent = make_record(std::string(1, '\1'), kDataLba + kRootSector, kSectorSize, 2);
  const auto readme_rec = make_record("README.TXT;1", kDataLba + kReadmeSector,
                                      static_cast<uint32_t>(fx.readme.size()), 0);
  const auto hello_rec = make_record("HELLO.BIN;1", kDataLba + kHelloSector,
                                     static_cast<uint32_t>(fx.hello.size()), 0);
  const auto dir1_rec = make_record("DIR1", kDataLba + kSubdirSector, kSectorSize, 2);

  std::vector<uint8_t> root_dir(kSectorSize, 0);
  size_t rp = 0;
  for (const auto* rec : {&root_self, &root_parent, &readme_rec, &hello_rec, &dir1_rec}) {
    std::memcpy(root_dir.data() + rp, rec->data(), rec->size());
    rp += rec->size();
  }

  const auto sub_self = make_record(std::string(1, '\0'), kDataLba + kSubdirSector, kSectorSize, 2);
  const auto sub_parent = make_record(std::string(1, '\1'), kDataLba + kRootSector, kSectorSize, 2);
  const auto subfile_rec = make_record("FILE.TXT;1", kDataLba + kSubFileSector,
                                       static_cast<uint32_t>(fx.subfile.size()), 0);
  std::vector<uint8_t> sub_dir(kSectorSize, 0);
  size_t sp = 0;
  for (const auto* rec : {&sub_self, &sub_parent, &subfile_rec}) {
    std::memcpy(sub_dir.data() + sp, rec->data(), rec->size());
    sp += rec->size();
  }

  // Path table (little-endian).
  std::vector<uint8_t> path_table;
  {
    size_t p = path_table.size();
    path_table.resize(p + 10, 0);
    path_table[p++] = 1;
    path_table[p++] = 0;
    put_le32(path_table, p, kDataLba + kRootSector);
    put_le16(path_table, p, 1);
    path_table[p++] = 0;
    path_table[p++] = 0;
    p = path_table.size();
    path_table.resize(p + 12, 0);
    path_table[p++] = 4;
    path_table[p++] = 0;
    put_le32(path_table, p, kDataLba + kSubdirSector);
    put_le16(path_table, p, 1);
    std::memcpy(path_table.data() + p, "DIR1", 4);
    p += 4;
  }

  const auto pvd = build_pvd(volume_sectors,
                             static_cast<uint32_t>(path_table.size()),
                             kDataLba + kPathTableSector, root_self);
  std::vector<uint8_t> term(kSectorSize, 0);
  term[0] = 255;
  std::memcpy(term.data() + 1, "CD001", 5);
  term[6] = 1;

  fx.track03.assign(static_cast<size_t>(kTrackSectors) * 2352, 0);
  auto put_sector = [&](uint32_t sector, const std::vector<uint8_t>& payload) {
    const size_t offset = static_cast<size_t>(sector) * 2352 + 16;
    const size_t n = std::min<size_t>(payload.size(), kSectorSize);
    std::memcpy(fx.track03.data() + offset, payload.data(), n);
  };
  put_sector(0, fx.ipbin);
  put_sector(kPvdSector, pvd);
  put_sector(kTermSector, term);
  put_sector(kPathTableSector, path_table);
  put_sector(kRootSector, root_dir);
  put_sector(kSubdirSector, sub_dir);
  put_sector(kReadmeSector, std::vector<uint8_t>(fx.readme.begin(), fx.readme.end()));
  put_sector(kHelloSector, std::vector<uint8_t>(fx.hello.begin(), fx.hello.end()));
  put_sector(kSubFileSector, std::vector<uint8_t>(fx.subfile.begin(), fx.subfile.end()));

  testutil::write_bytes(dir / "track01.bin",
                        std::vector<uint8_t>(static_cast<size_t>(track01_sectors) * 2352, 0));
  testutil::write_bytes(dir / "track02.bin",
                        std::vector<uint8_t>(static_cast<size_t>(track02_sectors) * 2352, 0));
  testutil::write_bytes(dir / "track03.bin", fx.track03);

  const std::string gdi = "3\n"
                          "1 0 4 2352 track01.bin 0\n"
                          "2 100 0 2352 track02.bin 0\n"
                          "3 45000 4 2352 track03.bin 0\n";
  testutil::write_text(dir / "game.gdi", gdi);
  fx.gdi_path = (dir / "game.gdi").string();
  return fx;
}

// A Windows CE style layout, the shape reported in OpenROMs/dctool#1: the game
// files live in track03 with a wide blank gap after the directory records, two
// CD-DA tracks sit in the high-density area, and the kernel (0WINCEOS.BIN) is
// alone in a later data track. The final track is numbered 26 in the real disc
// (Bust-A-Move 4, T-8117N).
constexpr uint32_t kWinceDataLba = 45000;
constexpr uint32_t kWinceTrackSectors = 1000;
constexpr uint32_t kWinceFirstFileLba = 45600;
constexpr uint32_t kWinceLastTocSector = kWinceDataLba + 23;
constexpr uint32_t kWinceLastTrackLba = 46100;

struct WinceFixture {
  fs::path dir;
  std::string gdi_path;
  // Absolute ISO9660 path (without the ;1 version) -> file contents.
  std::vector<std::pair<std::string, std::string>> files;
};

inline std::string wince_bytes(size_t size, char seed) {
  std::string value(size, '\0');
  for (size_t i = 0; i < size; ++i) {
    value[i] = static_cast<char>(seed + (i % 16));
  }
  return value;
}

inline WinceFixture make_wince(const fs::path& dir) {
  WinceFixture fx;
  fx.dir = dir;
  fs::create_directories(dir);

  struct FileSpec {
    const char* name;   // raw record name, version included
    const char* path;   // absolute ISO9660 path used for comparison
    uint32_t lba;
    size_t size;
    char seed;
  };
  const FileSpec specs[] = {
      {"0GDTEX.PVR;1", "/0GDTEX.PVR", kWinceDataLba + 600, 5000, 'A'},
      {"A.PVR;1", "/IMAGE/A.PVR", kWinceDataLba + 700, 4000, 'B'},
      {"B.PCM;1", "/WAVE/B.PCM", kWinceDataLba + 800, 3000, 'C'},
      {"BM4.EXE;1", "/WINCE/BM4.EXE", kWinceDataLba + 900, 6000, 'D'},
      {"0WINCEOS.BIN;1", "/0WINCEOS.BIN", kWinceLastTrackLba, 20000, 'E'},
      {"EXTRA.DAT;1", "/WINCE/EXTRA.DAT", kWinceLastTrackLba + 20, 1000, 'F'},
  };

  std::vector<std::string> contents;
  for (const auto& spec : specs) {
    contents.push_back(wince_bytes(spec.size, spec.seed));
    fx.files.emplace_back(spec.path, contents.back());
  }

  const auto root_self = make_record(std::string(1, '\0'), kWinceDataLba + 19, kSectorSize, 2);
  const auto root_parent = make_record(std::string(1, '\1'), kWinceDataLba + 19, kSectorSize, 2);
  const auto image_dir = make_record("IMAGE", kWinceDataLba + 20, kSectorSize, 2);
  const auto wave_dir = make_record("WAVE", kWinceDataLba + 21, kSectorSize, 2);
  const auto wince_dir = make_record("WINCE", kWinceDataLba + 22, kSectorSize, 2);
  const auto gdtex_rec = make_record(specs[0].name, specs[0].lba,
                                     static_cast<uint32_t>(specs[0].size), 0);
  const auto winceos_rec = make_record(specs[4].name, specs[4].lba,
                                       static_cast<uint32_t>(specs[4].size), 0);

  auto build_dir = [](const std::vector<std::vector<uint8_t>>& records) {
    std::vector<uint8_t> data(kSectorSize, 0);
    size_t offset = 0;
    for (const auto& record : records) {
      std::memcpy(data.data() + offset, record.data(), record.size());
      offset += record.size();
    }
    return data;
  };

  const auto root_dir = build_dir({root_self, root_parent, gdtex_rec,
                                   winceos_rec, image_dir, wave_dir,
                                   wince_dir});
  const auto image_dir_data = build_dir(
      {make_record(std::string(1, '\0'), kWinceDataLba + 20, kSectorSize, 2),
       make_record(std::string(1, '\1'), kWinceDataLba + 19, kSectorSize, 2),
       make_record(specs[1].name, specs[1].lba,
                   static_cast<uint32_t>(specs[1].size), 0)});
  const auto wave_dir_data = build_dir(
      {make_record(std::string(1, '\0'), kWinceDataLba + 21, kSectorSize, 2),
       make_record(std::string(1, '\1'), kWinceDataLba + 19, kSectorSize, 2),
       make_record(specs[2].name, specs[2].lba,
                   static_cast<uint32_t>(specs[2].size), 0)});
  const auto wince_dir_data = build_dir(
      {make_record(std::string(1, '\0'), kWinceDataLba + 22, kSectorSize, 2),
       make_record(std::string(1, '\1'), kWinceDataLba + 19, kSectorSize, 2),
       make_record(specs[3].name, specs[3].lba,
                   static_cast<uint32_t>(specs[3].size), 0),
       make_record(specs[5].name, specs[5].lba,
                   static_cast<uint32_t>(specs[5].size), 0)});

  // Little-endian path table: root, IMAGE, WAVE, WINCE.
  std::vector<uint8_t> path_table;
  auto add_path = [&path_table](const std::string& name, uint32_t lba) {
    size_t p = path_table.size();
    path_table.resize(p + 8 + name.size() + (name.size() % 2), 0);
    path_table[p++] = static_cast<uint8_t>(name.size());
    path_table[p++] = 0;
    put_le32(path_table, p, lba);
    put_le16(path_table, p, 1);
    std::memcpy(path_table.data() + p, name.data(), name.size());
  };
  add_path(std::string(1, '\0'), kWinceDataLba + 19);
  add_path("IMAGE", kWinceDataLba + 20);
  add_path("WAVE", kWinceDataLba + 21);
  add_path("WINCE", kWinceDataLba + 22);

  const auto pvd = build_pvd(kWinceTrackSectors,
                             static_cast<uint32_t>(path_table.size()),
                             kWinceDataLba + kPathTableSector, root_self);
  std::vector<uint8_t> term(kSectorSize, 0);
  term[0] = 255;
  std::memcpy(term.data() + 1, "CD001", 5);
  term[6] = 1;

  std::vector<uint8_t> track03(
      static_cast<size_t>(kWinceTrackSectors) * 2352, 0);
  auto put_sector = [](std::vector<uint8_t>& track, uint32_t base,
                       uint32_t sector, const std::vector<uint8_t>& payload) {
    const size_t offset = static_cast<size_t>(sector - base) * 2352 + 16;
    const size_t length = std::min<size_t>(payload.size(), kSectorSize);
    std::memcpy(track.data() + offset, payload.data(), length);
  };
  // Spills a payload across consecutive 2352-byte sectors (16-byte headers).
  auto put_data = [](std::vector<uint8_t>& track, uint32_t base, uint32_t lba,
                     const std::vector<uint8_t>& payload) {
    for (size_t offset = 0; offset < payload.size(); offset += kSectorSize) {
      const size_t chunk = std::min<size_t>(kSectorSize, payload.size() - offset);
      const size_t at =
          static_cast<size_t>(lba - base + offset / kSectorSize) * 2352 + 16;
      std::memcpy(track.data() + at, payload.data() + offset, chunk);
    }
  };
  std::vector<uint8_t> ipbin(kSectorSize, 0x20);
  std::memcpy(ipbin.data(), "SEGA SEGAKATANA", 15);
  put_sector(track03, kWinceDataLba, kWinceDataLba, ipbin);
  put_sector(track03, kWinceDataLba, kWinceDataLba + kPvdSector, pvd);
  put_sector(track03, kWinceDataLba, kWinceDataLba + kTermSector, term);
  put_sector(track03, kWinceDataLba, kWinceDataLba + kPathTableSector, path_table);
  put_sector(track03, kWinceDataLba, kWinceDataLba + 19, root_dir);
  put_sector(track03, kWinceDataLba, kWinceDataLba + 20, image_dir_data);
  put_sector(track03, kWinceDataLba, kWinceDataLba + 21, wave_dir_data);
  put_sector(track03, kWinceDataLba, kWinceDataLba + 22, wince_dir_data);
  for (size_t index = 0; index < 4; ++index) {
    const auto& spec = specs[index];
    put_data(track03, kWinceDataLba, spec.lba,
             std::vector<uint8_t>(contents[index].begin(),
                                  contents[index].end()));
  }

  // The final data track holds 0WINCEOS.BIN and one extra file of WINCE/.
  std::vector<uint8_t> track26(static_cast<size_t>(30) * 2352, 0);
  for (size_t index = 4; index < 6; ++index) {
    const auto& spec = specs[index];
    put_data(track26, kWinceLastTrackLba, spec.lba,
             std::vector<uint8_t>(contents[index].begin(),
                                  contents[index].end()));
  }

  testutil::write_bytes(dir / "track01.bin", std::vector<uint8_t>(2352, 0));
  testutil::write_bytes(dir / "track02.bin", std::vector<uint8_t>(2352, 0));
  testutil::write_bytes(dir / "track03.bin", track03);
  testutil::write_bytes(dir / "track04.bin",
                        std::vector<uint8_t>(static_cast<size_t>(20) * 2352, 0));
  testutil::write_bytes(dir / "track05.bin",
                        std::vector<uint8_t>(static_cast<size_t>(20) * 2352, 0));
  testutil::write_bytes(dir / "track26.bin", track26);

  const std::string gdi = "6\n"
                          "1 0 4 2352 track01.bin 0\n"
                          "2 150 0 2352 track02.bin 0\n"
                          "3 45000 4 2352 track03.bin 0\n"
                          "4 46000 0 2352 track04.bin 0\n"
                          "5 46020 0 2352 track05.bin 0\n"
                          "26 46100 4 2352 track26.bin 0\n";
  testutil::write_text(dir / "game.gdi", gdi);
  fx.gdi_path = (dir / "game.gdi").string();
  return fx;
}

}  // namespace gdifix
