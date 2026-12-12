#include "iso9660_reader.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <stdexcept>

namespace dctool {
namespace {

constexpr uint32_t kSectorSize = 2048;

class Cursor {
 public:
  explicit Cursor(const std::vector<uint8_t>& buffer) : buffer_(buffer) {}

  size_t pos() const { return pos_; }
  void seek(size_t p) { pos_ = p; }
  bool at_end() const { return pos_ >= buffer_.size(); }
  size_t remaining() const { return buffer_.size() - std::min(pos_, buffer_.size()); }

  void need(size_t n) const {
    if (pos_ + n > buffer_.size()) {
      throw std::runtime_error("ISO9660: truncated record");
    }
  }

  uint8_t u8() {
    need(1);
    return buffer_[pos_++];
  }

  void skip(size_t n) {
    need(n);
    pos_ += n;
  }

  std::string str(size_t n) {
    need(n);
    std::string value(reinterpret_cast<const char*>(buffer_.data() + pos_), n);
    pos_ += n;
    // iso9660.py's _unpack_string() strips trailing spaces only.
    const auto end = value.find_last_not_of(' ');
    return end == std::string::npos ? std::string() : value.substr(0, end + 1);
  }

  std::vector<uint8_t> raw(size_t n) {
    need(n);
    std::vector<uint8_t> out(buffer_.begin() + pos_, buffer_.begin() + pos_ + n);
    pos_ += n;
    return out;
  }

  uint16_t le16() {
    need(2);
    const uint16_t v = static_cast<uint16_t>(buffer_[pos_]) |
                       static_cast<uint16_t>(buffer_[pos_ + 1]) << 8;
    pos_ += 2;
    return v;
  }

  uint16_t be16() {
    need(2);
    const uint16_t v = static_cast<uint16_t>(buffer_[pos_]) << 8 |
                       static_cast<uint16_t>(buffer_[pos_ + 1]);
    pos_ += 2;
    return v;
  }

  uint32_t le32() {
    need(4);
    uint32_t v = static_cast<uint32_t>(buffer_[pos_]) |
                 static_cast<uint32_t>(buffer_[pos_ + 1]) << 8 |
                 static_cast<uint32_t>(buffer_[pos_ + 2]) << 16 |
                 static_cast<uint32_t>(buffer_[pos_ + 3]) << 24;
    pos_ += 4;
    return v;
  }

  uint32_t be32() {
    need(4);
    uint32_t v = static_cast<uint32_t>(buffer_[pos_]) << 24 |
                 static_cast<uint32_t>(buffer_[pos_ + 1]) << 16 |
                 static_cast<uint32_t>(buffer_[pos_ + 2]) << 8 |
                 static_cast<uint32_t>(buffer_[pos_ + 3]);
    pos_ += 4;
    return v;
  }

  // Both-endian fields are stored little-endian then big-endian. iso9660.py's
  // _unpack_both() asserts the two halves agree; do the same.
  uint16_t both16() {
    const uint16_t le = le16();
    const uint16_t be = be16();
    if (le != be) throw std::runtime_error("ISO9660: endian mismatch (16-bit)");
    return le;
  }

  uint32_t both32() {
    const uint32_t le = le32();
    const uint32_t be = be32();
    if (le != be) throw std::runtime_error("ISO9660: endian mismatch (32-bit)");
    return le;
  }

 private:
  const std::vector<uint8_t>& buffer_;
  size_t pos_ = 0;
};

bool parse_record_at(Cursor& cursor, IsoRecord& record) {
  const size_t start = cursor.pos();
  const uint8_t length = cursor.u8();
  if (length == 0) return false;

  cursor.u8();  // extended attribute record length (ignored)
  record.ex_loc = cursor.both32();
  record.ex_len = cursor.both32();
  for (auto& byte : record.datetime) byte = cursor.u8();
  record.flags = cursor.u8();
  record.interleave_unit_size = cursor.u8();
  record.interleave_gap_size = cursor.u8();
  record.volume_sequence = cursor.both16();

  const uint8_t name_length = cursor.u8();
  record.name = cursor.str(name_length);
  const auto version = record.name.find(';');
  if (version != std::string::npos) record.name = record.name.substr(0, version);
  if (record.name == std::string(1, '\0')) record.name.clear();

  if (name_length % 2 == 0) cursor.skip(1);

  const size_t consumed = cursor.pos() - start;
  if (length >= 1 && consumed != length) {
    // Keep the cursor aligned to the declared record length even if the
    // record was malformed.
    cursor.seek(start + length);
  }
  return true;
}

}  // namespace

Iso9660::Iso9660(SectorReader reader) : reader_(std::move(reader)) {
  parse_volume_descriptors();
  parse_path_table();
}

std::vector<uint8_t> Iso9660::read_bytes(uint64_t lba, uint64_t length) const {
  if (length == 0) return {};
  const uint64_t sectors = (length + kSectorSize - 1) / kSectorSize;
  std::vector<uint8_t> data = reader_(lba, static_cast<uint32_t>(sectors));
  if (data.size() > length) data.resize(static_cast<size_t>(length));
  return data;
}

void Iso9660::parse_volume_descriptors() {
  uint64_t sector = 0x10;
  bool found_pvd = false;
  while (true) {
    std::vector<uint8_t> buffer = reader_(sector, 1);
    if (buffer.size() < kSectorSize) {
      throw std::runtime_error("ISO9660: truncated volume descriptor");
    }
    ++sector;
    const uint8_t type = buffer[0];
    if (type == 1) {
      Cursor cursor(buffer);
      cursor.seek(1);
      pvd_.type_code = cursor.str(5);
      pvd_.standard_identifier = cursor.u8();
      cursor.skip(1);
      pvd_.system_identifier = cursor.str(32);
      pvd_.volume_identifier = cursor.str(32);
      cursor.skip(8);
      pvd_.volume_space_size = cursor.both32();
      cursor.skip(32);
      pvd_.volume_set_size = cursor.both16();
      pvd_.volume_seq_num = cursor.both16();
      pvd_.logical_block_size = cursor.both16();
      pvd_.path_table_size = cursor.both32();
      pvd_.path_table_l_loc = static_cast<int32_t>(cursor.le32());
      pvd_.path_table_opt_l_loc = static_cast<int32_t>(cursor.le32());
      pvd_.path_table_m_loc = static_cast<int32_t>(cursor.be32());
      pvd_.path_table_opt_m_loc = static_cast<int32_t>(cursor.be32());
      parse_record_at(cursor, pvd_.root);
      pvd_.volume_set_identifier = cursor.str(128);
      pvd_.publisher_identifier = cursor.str(128);
      pvd_.data_preparer_identifier = cursor.str(128);
      pvd_.application_identifier = cursor.str(128);
      pvd_.copyright_file_identifier = cursor.str(38);
      pvd_.abstract_file_identifier = cursor.str(36);
      pvd_.bibliographic_file_identifier = cursor.str(37);
      auto read_datetime = [&](std::array<uint8_t, 17>& out) {
        for (auto& byte : out) byte = cursor.u8();
      };
      read_datetime(pvd_.volume_datetime_created);
      read_datetime(pvd_.volume_datetime_modified);
      read_datetime(pvd_.volume_datetime_expires);
      read_datetime(pvd_.volume_datetime_effective);
      pvd_.file_structure_version = cursor.u8();
      found_pvd = true;
    } else if (type == 255) {
      break;
    }
  }
  if (!found_pvd) {
    throw std::runtime_error("ISO9660: no primary volume descriptor found");
  }
}

void Iso9660::parse_path_table() {
  if (pvd_.path_table_size == 0) return;
  std::vector<uint8_t> buffer =
      read_bytes(static_cast<uint64_t>(pvd_.path_table_l_loc),
                 pvd_.path_table_size);
  Cursor cursor(buffer);
  uint64_t remaining = pvd_.path_table_size;
  while (remaining > 0 && !cursor.at_end()) {
    const uint8_t name_length = cursor.u8();
    cursor.u8();  // extended attribute record length
    IsoPathEntry entry;
    entry.ex_loc = cursor.le32();
    entry.parent = cursor.le16();
    entry.name = cursor.str(name_length);
    if (entry.name == std::string(1, '\0')) entry.name.clear();
    if (name_length % 2 == 1) cursor.skip(1);
    paths_.push_back(entry);
    const uint64_t consumed = 8 + name_length + (name_length % 2);
    if (consumed > remaining) break;
    remaining -= consumed;
  }
}

std::vector<IsoRecord> Iso9660::children(const IsoRecord& dir) const {
  std::vector<IsoRecord> result;
  if (dir.ex_len == 0) return result;

  std::vector<uint8_t> buffer = read_bytes(dir.ex_loc, dir.ex_len);
  Cursor cursor(buffer);

  IsoRecord self;
  if (!parse_record_at(cursor, self)) return result;
  IsoRecord parent;
  parse_record_at(cursor, parent);

  const uint64_t bound = std::min<uint64_t>(
      self.ex_len != 0 ? self.ex_len : dir.ex_len, buffer.size());
  const uint64_t sectors = (bound + kSectorSize - 1) / kSectorSize;
  last_toc_sector_ =
      std::max<uint64_t>(last_toc_sector_, dir.ex_loc + sectors);

  while (cursor.pos() < bound) {
    const size_t record_start = cursor.pos();
    if (record_start >= buffer.size()) break;
    IsoRecord record;
    if (!parse_record_at(cursor, record)) {
      // A zero length marks the end of the records in this sector; skip to
      // the next sector boundary just like the original implementation.
      const size_t relative = cursor.pos() % kSectorSize;
      const size_t advance = kSectorSize - relative;
      if (cursor.pos() + advance > buffer.size()) break;
      cursor.skip(advance);
    } else {
      result.push_back(record);
    }
  }
  return result;
}

IsoRecord Iso9660::find_record(const std::string& path) const {
  std::string normalized = path;
  std::transform(normalized.begin(), normalized.end(), normalized.begin(),
                 [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
  const auto first = normalized.find_first_not_of('/');
  if (first == std::string::npos) return root();
  const auto last = normalized.find_last_not_of('/');
  normalized = normalized.substr(first, last - first + 1);

  IsoRecord current = root();
  size_t start = 0;
  while (start <= normalized.size()) {
    const size_t slash = normalized.find('/', start);
    const std::string part =
        normalized.substr(start, slash == std::string::npos ? std::string::npos
                                                            : slash - start);
    bool found = false;
    for (const auto& child : children(current)) {
      if (child.name == part) {
        current = child;
        found = true;
        break;
      }
    }
    if (!found) throw std::runtime_error("Path not found: " + path);
    if (slash == std::string::npos) break;
    start = slash + 1;
  }
  return current;
}

std::vector<uint8_t> Iso9660::read_file(const IsoRecord& rec) const {
  return read_bytes(rec.ex_loc, rec.ex_len);
}

std::vector<Iso9660::TreeEntry> Iso9660::all_entries() const {
  std::vector<TreeEntry> entries;
  std::function<void(const IsoRecord&, const std::string&)> walk =
      [&](const IsoRecord& dir, const std::string& prefix) {
        for (const auto& child : children(dir)) {
          const std::string child_path = prefix + "/" + child.name;
          entries.push_back({child, child_path});
          if (child.is_dir()) walk(child, child_path);
        }
      };
  walk(root(), std::string());
  walked_ = true;
  return entries;
}

uint64_t Iso9660::last_toc_sector() const {
  if (!walked_) all_entries();
  return last_toc_sector_;
}

}  // namespace dctool
