#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace dctool {

// Reads `count` 2048-byte logical sectors starting at `lba`.
// The returned buffer may be shorter than count*2048 when the source ends.
using SectorReader =
    std::function<std::vector<uint8_t>(uint64_t lba, uint32_t count)>;

struct IsoRecord {
  uint32_t ex_loc = 0;  // extent LBA
  uint32_t ex_len = 0;  // extent length in bytes
  std::array<uint8_t, 7> datetime{};
  uint8_t flags = 0;
  uint8_t interleave_unit_size = 0;
  uint8_t interleave_gap_size = 0;
  uint16_t volume_sequence = 0;
  std::string name;  // without the ;version suffix

  bool is_dir() const { return (flags & 2) != 0; }
};

struct IsoPathEntry {
  uint32_t ex_loc = 0;
  uint16_t parent = 0;
  std::string name;
};

struct IsoPvd {
  std::string type_code;
  uint8_t standard_identifier = 0;
  std::string system_identifier;
  std::string volume_identifier;
  uint32_t volume_space_size = 0;
  uint16_t volume_set_size = 0;
  uint16_t volume_seq_num = 0;
  uint16_t logical_block_size = 0;
  uint32_t path_table_size = 0;
  int32_t path_table_l_loc = 0;
  int32_t path_table_opt_l_loc = 0;
  int32_t path_table_m_loc = 0;
  int32_t path_table_opt_m_loc = 0;
  IsoRecord root;
  std::string volume_set_identifier;
  std::string publisher_identifier;
  std::string data_preparer_identifier;
  std::string application_identifier;
  std::string copyright_file_identifier;
  std::string abstract_file_identifier;
  std::string bibliographic_file_identifier;
  std::array<uint8_t, 17> volume_datetime_created{};
  std::array<uint8_t, 17> volume_datetime_modified{};
  std::array<uint8_t, 17> volume_datetime_expires{};
  std::array<uint8_t, 17> volume_datetime_effective{};
  uint8_t file_structure_version = 0;
};

// Port of iso9660.py by Barney Gale (BSD). The public surface mirrors the
// Python class: volume descriptors, path table, directory records and file
// extents. All multi-byte fields are stored both-endian and verified equal,
// exactly like the original _unpack_both().
class Iso9660 {
 public:
  struct TreeEntry {
    IsoRecord record;
    std::string path;  // absolute, e.g. "/DIR/FILE.TXT"
  };

  explicit Iso9660(SectorReader reader);

  const IsoPvd& pvd() const { return pvd_; }
  const std::vector<IsoPathEntry>& paths() const { return paths_; }
  const IsoRecord& root() const { return pvd_.root; }

  // Immediate children of a directory record (its "." and ".." entries are
  // skipped, matching _unpack_dir_children()).
  std::vector<IsoRecord> children(const IsoRecord& dir) const;

  // Look up a record by absolute path, walking the directory tree from root
  // (the same route gditools' get_record() takes).
  IsoRecord find_record(const std::string& path) const;

  std::vector<uint8_t> read_file(const IsoRecord& rec) const;

  // Full recursive walk in depth-first order. Directories appear before their
  // contents; paths are absolute with a leading '/'.
  std::vector<TreeEntry> all_entries() const;

  // Highest logical sector touched while parsing directory records. Mirrors
  // gditools' _last_read_toc_sector, used by gdishrink() to find where the
  // TOC metadata ends.
  uint64_t last_toc_sector() const;

 private:
  std::vector<uint8_t> read_bytes(uint64_t lba, uint64_t length) const;
  void parse_volume_descriptors();
  void parse_path_table();

  SectorReader reader_;
  IsoPvd pvd_;
  std::vector<IsoPathEntry> paths_;
  mutable uint64_t last_toc_sector_ = 0;
  mutable bool walked_ = false;
};

}  // namespace dctool
