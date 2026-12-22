#include "ipbin_editor.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <set>
#include <sstream>
#include <stdexcept>

#include "common.h"
#include "fs_utils.h"
#include "gdi_reader.h"

namespace dctool {
namespace {

struct IpbinFieldDef {
  int offset;
  int length;
  const char* name;
};

const IpbinFieldDef kIpbinFields[] = {
    {0x00, 16, "hardware_id"},    {0x10, 16, "maker_id"},
    {0x20, 10, "product_number"}, {0x2A, 6, "product_version"},
    {0x30, 8, "release_date"},    {0x38, 8, "boot_filename"},
    {0x40, 16, "software_type"},  {0x50, 8, "region_code"},
    {0x58, 8, "peripherals"},     {0x60, 16, "product_name"},
    {0x70, 16, "product_name_2"}};

std::string latin1_to_utf8(const std::vector<uint8_t>& bytes) {
  std::string out;
  out.reserve(bytes.size() * 2);
  for (uint8_t value : bytes) {
    if (value < 0x80) {
      out.push_back(static_cast<char>(value));
    } else {
      out.push_back(static_cast<char>(0xC0 | (value >> 6)));
      out.push_back(static_cast<char>(0x80 | (value & 0x3F)));
    }
  }
  return out;
}

std::vector<uint8_t> utf8_to_latin1(const std::string& text) {
  std::vector<uint8_t> out;
  out.reserve(text.size());
  for (size_t i = 0; i < text.size();) {
    const unsigned char c = static_cast<unsigned char>(text[i]);
    uint32_t codepoint = 0;
    size_t length = 1;
    if (c < 0x80) {
      codepoint = c;
    } else if ((c & 0xE0) == 0xC0 && i + 1 < text.size()) {
      codepoint = ((c & 0x1F) << 6) |
                  (static_cast<unsigned char>(text[i + 1]) & 0x3F);
      length = 2;
    } else if ((c & 0xF0) == 0xE0 && i + 2 < text.size()) {
      codepoint = ((c & 0x0F) << 12) |
                  ((static_cast<unsigned char>(text[i + 1]) & 0x3F) << 6) |
                  (static_cast<unsigned char>(text[i + 2]) & 0x3F);
      length = 3;
    } else if ((c & 0xF8) == 0xF0 && i + 3 < text.size()) {
      codepoint = ((c & 0x07) << 18) |
                  ((static_cast<unsigned char>(text[i + 1]) & 0x3F) << 12) |
                  ((static_cast<unsigned char>(text[i + 2]) & 0x3F) << 6) |
                  (static_cast<unsigned char>(text[i + 3]) & 0x3F);
      length = 4;
    } else {
      codepoint = '?';
    }
    out.push_back(codepoint <= 0xFF ? static_cast<uint8_t>(codepoint)
                                    : static_cast<uint8_t>('?'));
    i += length;
  }
  return out;
}

std::vector<uint8_t> utf8_to_ascii(const std::string& text) {
  std::vector<uint8_t> out;
  out.reserve(text.size());
  for (unsigned char c : text) {
    out.push_back(c < 0x80 ? c : static_cast<uint8_t>('?'));
  }
  return out;
}

std::string region_name(char code) {
  if (code == 'J') return "Japan";
  if (code == 'U') return "USA";
  if (code == 'E') return "Europe";
  return {};
}

constexpr char kSegaSignature[] = "SEGA SEGAKATANA";
constexpr size_t kSegaSignatureLength = 15;

struct IpbinLocation {
  std::string path;
  std::string container;
  std::vector<uint64_t> offsets;
};

std::vector<uint8_t> read_at(const fs::path& path, uint64_t offset,
                             size_t length) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return {};
  in.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
  std::vector<uint8_t> data(length);
  in.read(reinterpret_cast<char*>(data.data()),
          static_cast<std::streamsize>(length));
  data.resize(static_cast<size_t>(in.gcount()));
  return data;
}

// Streams the file in 1 MiB chunks so a 700 MB CDI never lands in memory.
std::vector<uint64_t> scan_signature(const fs::path& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return {};
  constexpr size_t kChunk = 1u << 20;
  std::vector<uint8_t> buffer(kChunk + kSegaSignatureLength - 1);
  std::vector<uint64_t> offsets;
  uint64_t base = 0;
  size_t carry = 0;
  while (true) {
    in.read(reinterpret_cast<char*>(buffer.data() + carry),
            static_cast<std::streamsize>(kChunk));
    const size_t got = static_cast<size_t>(in.gcount());
    if (got == 0) break;
    const size_t total = carry + got;
    for (size_t i = 0; i + kSegaSignatureLength <= total; ++i) {
      if (std::memcmp(buffer.data() + i, kSegaSignature,
                      kSegaSignatureLength) == 0) {
        const uint64_t absolute = base + i;
        if (offsets.empty() || offsets.back() != absolute) {
          offsets.push_back(absolute);
        }
      }
    }
    if (got < kChunk) break;
    carry = std::min(kSegaSignatureLength - 1, total);
    std::memmove(buffer.data(), buffer.data() + total - carry, carry);
    base += total - carry;
  }
  return offsets;
}

std::string cue_file_name(const std::string& line) {
  const auto quote = line.find('"');
  if (quote != std::string::npos) {
    const auto end = line.find('"', quote + 1);
    if (end != std::string::npos) {
      return line.substr(quote + 1, end - quote - 1);
    }
  }
  std::istringstream iss(line);
  std::string command;
  std::string name;
  iss >> command >> name;
  return name;
}

std::vector<fs::path> cue_data_files(const fs::path& cue_path) {
  std::ifstream in(cue_path);
  if (!in) return {};
  std::vector<fs::path> files;
  std::set<std::string> seen;
  fs::path current;
  const fs::path dir = cue_path.parent_path();
  std::string line;
  while (std::getline(in, line)) {
    const std::string text = trim(line);
    const std::string upper = upper_ascii(text);
    if (upper.rfind("FILE ", 0) == 0) {
      const std::string name = cue_file_name(text);
      current = name.empty() ? fs::path() : dir / from_utf8(name);
      continue;
    }
    if (upper.rfind("TRACK ", 0) != 0) continue;
    const bool is_data =
        upper.find("MODE1") != std::string::npos ||
        upper.find("MODE2") != std::string::npos;
    if (!is_data || current.empty()) continue;
    const std::string key = to_utf8(current);
    if (seen.insert(key).second) files.push_back(current);
  }
  return files;
}

IpbinLocation locate_ipbin(const std::string& path) {
  const fs::path file = from_utf8(path);
  const std::string ext = lower_ascii(file.extension().string());
  if (ext == ".gdi") {
    std::vector<GdiTrack> data_tracks;
    for (const auto& track : parse_gdi(path)) {
      if (track.track_type == 4) data_tracks.push_back(track);
    }
    std::stable_sort(data_tracks.begin(), data_tracks.end(),
                     [](const GdiTrack& a, const GdiTrack& b) {
                       return (a.lba >= 45000) > (b.lba >= 45000);
                     });
    for (const auto& track : data_tracks) {
      const auto offsets = scan_signature(from_utf8(track.filename));
      if (!offsets.empty()) return {track.filename, "gdi", offsets};
    }
    throw std::runtime_error("No IP.BIN signature found in GDI tracks: " + path);
  }
  if (ext == ".cue") {
    for (const auto& track : cue_data_files(file)) {
      const auto offsets = scan_signature(track);
      if (!offsets.empty()) return {to_utf8(track), "cue", offsets};
    }
    throw std::runtime_error("No IP.BIN signature found in CUE/BIN tracks: " +
                             path);
  }
  if (ext == ".cdi") {
    const auto offsets = scan_signature(file);
    if (offsets.empty()) {
      throw std::runtime_error("No IP.BIN signature found in CDI: " + path);
    }
    return {path, "cdi", offsets};
  }

  const uint64_t size = path_size(file);
  if (size >= 2048) {
    const auto prefix = read_prefix(file, 2048);
    if (prefix.size() >= 2048 &&
        std::memcmp(prefix.data(), kSegaSignature, kSegaSignatureLength) == 0) {
      const auto offsets = scan_signature(file);
      return {path, size <= 32768 ? "raw" : "bin",
              offsets.empty() ? std::vector<uint64_t>{0} : offsets};
    }
  }
  const auto offsets = scan_signature(file);
  if (offsets.empty()) {
    if (size <= 32768) {
      throw std::runtime_error(
          "Not a valid Dreamcast IP.BIN (no SEGA SEGAKATANA signature found)");
    }
    throw std::runtime_error("No IP.BIN signature found in: " + path);
  }
  return {path, "bin", offsets};
}

}  // namespace

IpbinInfo read_ipbin(const std::string& path) {
  const fs::path file = from_utf8(path);
  if (!path_exists(file)) {
    throw std::runtime_error("IP.BIN not found: " + path);
  }
  const IpbinLocation location = locate_ipbin(path);
  const auto data = read_at(from_utf8(location.path), location.offsets.front(),
                            2048);
  if (data.size() < 2048) {
    throw std::runtime_error("IP.BIN block is truncated at offset " +
                             std::to_string(location.offsets.front()) + " in " +
                             location.path);
  }
  const std::string hardware_raw(reinterpret_cast<const char*>(data.data()), 16);
  const std::string hardware = trim_right(hardware_raw);
  if (hardware.find("SEGA") == std::string::npos) {
    throw std::runtime_error("Not a valid Dreamcast IP.BIN (hardware_id: \"" +
                             hardware + "\")");
  }

  IpbinInfo info;
  info.container = location.container;
  info.source_path = location.path;
  info.source_offsets = location.offsets;
  info.raw.assign(data.begin(), data.begin() + 2048);
  info.hardware_id = hardware;
  for (const auto& field : kIpbinFields) {
    const std::vector<uint8_t> raw(data.begin() + field.offset,
                                   data.begin() + field.offset + field.length);
    const std::string name(field.name);
    std::string decoded =
        (name == "product_name" || name == "product_name_2")
            ? latin1_to_utf8(raw)
            : std::string(raw.begin(), raw.end());
    decoded = trim_right(decoded);
    if (name == "maker_id") info.maker_id = decoded;
    else if (name == "product_number") info.product_number = decoded;
    else if (name == "product_version") info.product_version = decoded;
    else if (name == "release_date") info.release_date = decoded;
    else if (name == "boot_filename") info.boot_filename = decoded;
    else if (name == "software_type") info.software_type = decoded;
    else if (name == "region_code") info.region_code = decoded;
    else if (name == "peripherals") info.peripherals = decoded;
    else if (name == "product_name") info.product_name = decoded;
    else if (name == "product_name_2") info.product_name_2 = decoded;
  }
  for (const char code : std::string("JUE")) {
    if (info.region_code.find(code) != std::string::npos) {
      info.regions.push_back(region_name(code));
    }
  }
  return info;
}

void write_ipbin(const IpbinInfo& info, const std::string& output_path) {
  if (info.raw.size() < 2048) {
    throw std::runtime_error(
        "fields must contain valid _raw buffer of 2048 bytes");
  }
  std::vector<uint8_t> data(info.raw.begin(), info.raw.begin() + 2048);

  for (const auto& field : kIpbinFields) {
    const std::string name(field.name);
    const std::string* value = nullptr;
    if (name == "hardware_id") value = &info.hardware_id;
    else if (name == "maker_id") value = &info.maker_id;
    else if (name == "product_number") value = &info.product_number;
    else if (name == "product_version") value = &info.product_version;
    else if (name == "release_date") value = &info.release_date;
    else if (name == "boot_filename") value = &info.boot_filename;
    else if (name == "software_type") value = &info.software_type;
    else if (name == "region_code") value = &info.region_code;
    else if (name == "peripherals") value = &info.peripherals;
    else if (name == "product_name") value = &info.product_name;
    else if (name == "product_name_2") value = &info.product_name_2;
    if (!value) continue;

    const bool latin1 = name == "product_name" || name == "product_name_2";
    const std::vector<uint8_t> encoded =
        latin1 ? utf8_to_latin1(*value) : utf8_to_ascii(*value);
    std::vector<uint8_t> padded(static_cast<size_t>(field.length), 0x20);
    for (size_t i = 0; i < padded.size() && i < encoded.size(); ++i) {
      padded[i] = encoded[i];
    }
    for (int i = 0; i < field.length; ++i) {
      data[field.offset + i] = padded[static_cast<size_t>(i)];
    }
  }

  if (!info.regions.empty()) {
    std::string codes;
    for (const char code : std::string("JUE")) {
      const std::string name = region_name(code);
      if (std::find(info.regions.begin(), info.regions.end(), name) !=
          info.regions.end()) {
        codes.push_back(code);
      }
    }
    std::vector<uint8_t> padded(8, 0x20);
    for (size_t i = 0; i < padded.size() && i < codes.size(); ++i) {
      padded[i] = static_cast<uint8_t>(codes[i]);
    }
    for (int i = 0; i < 8; ++i) data[0x50 + i] = padded[static_cast<size_t>(i)];
  }

  std::ofstream out(from_utf8(output_path), std::ios::binary | std::ios::trunc);
  if (!out) {
    throw std::runtime_error("Cannot write IP.BIN: " + output_path);
  }
  out.write(reinterpret_cast<const char*>(data.data()),
            static_cast<std::streamsize>(data.size()));
}

void write_ipbin_in_place(const IpbinInfo& info) {
  if (info.source_path.empty() || info.source_offsets.empty()) {
    throw std::runtime_error("IP.BIN source location is not available");
  }
  const fs::path temp =
      fs::temp_directory_path() /
      from_utf8("dctool_ipbin_" + unique_suffix() + ".bin");
  write_ipbin(info, to_utf8(temp));
  const auto data = read_file(temp);
  std::error_code ec;
  fs::remove(temp, ec);
  if (data.size() != 2048) {
    throw std::runtime_error("Could not serialize the IP.BIN block");
  }

  std::fstream io(from_utf8(info.source_path),
                  std::ios::binary | std::ios::in | std::ios::out);
  if (!io) {
    throw std::runtime_error("Cannot open " + info.source_path +
                             " for in-place IP.BIN writing");
  }
  for (uint64_t offset : info.source_offsets) {
    io.seekp(static_cast<std::streamoff>(offset), std::ios::beg);
    io.write(reinterpret_cast<const char*>(data.data()),
             static_cast<std::streamsize>(data.size()));
    if (!io) {
      throw std::runtime_error("Could not write IP.BIN at offset " +
                               std::to_string(offset) + " in " +
                               info.source_path);
    }
  }
}

void set_region_free(IpbinInfo& info) {
  info.regions = {"Japan", "USA", "Europe"};
  info.region_code = "JUE";
}

void set_regions(IpbinInfo& info, const std::string& codes) {
  const std::string upper = upper_ascii(codes);
  if (upper == "KEEP") return;
  std::vector<std::string> regions;
  for (const char code : std::string("JUE")) {
    if (upper.find(code) != std::string::npos) regions.push_back(region_name(code));
  }
  if (regions.empty()) {
    throw std::runtime_error("--region must be keep, J, U, E, or a combination");
  }
  info.regions = regions;
  std::string codes_out;
  for (const char code : std::string("JUE")) {
    if (upper.find(code) != std::string::npos) codes_out.push_back(code);
  }
  info.region_code = codes_out;
}

void set_vga(IpbinInfo& info, bool enabled) {
  int flags = 0;
  try {
    flags = static_cast<int>(std::stoul(trim(info.peripherals), nullptr, 16));
  } catch (...) {
    flags = 0;
  }
  if (enabled) {
    flags |= (1 << 4);
  } else {
    flags &= ~(1 << 4);
  }
  char buffer[32];
  std::snprintf(buffer, sizeof(buffer), "%08X", flags);
  info.peripherals = buffer;
}

std::string ipbin_json(const IpbinInfo& info, const std::string& path) {
  std::ostringstream os;
  os << "{";
  os << "\"path\":" << json_string(path) << ",";
  os << "\"hardware_id\":" << json_string(info.hardware_id) << ",";
  os << "\"maker_id\":" << json_string(info.maker_id) << ",";
  os << "\"product_number\":" << json_string(info.product_number) << ",";
  os << "\"product_version\":" << json_string(info.product_version) << ",";
  os << "\"release_date\":" << json_string(info.release_date) << ",";
  os << "\"boot_filename\":" << json_string(info.boot_filename) << ",";
  os << "\"software_type\":" << json_string(info.software_type) << ",";
  os << "\"region_code\":" << json_string(info.region_code) << ",";
  os << "\"peripherals\":" << json_string(info.peripherals) << ",";
  os << "\"product_name\":" << json_string(info.product_name) << ",";
  os << "\"product_name_2\":" << json_string(info.product_name_2) << ",";
  os << "\"regions\":[";
  for (size_t i = 0; i < info.regions.size(); ++i) {
    if (i) os << ",";
    os << json_string(info.regions[i]);
  }
  os << "],\"container\":" << json_string(info.container) << ",";
  os << "\"source\":" << json_string(info.source_path) << ",";
  os << "\"offset\":"
     << (info.source_offsets.empty() ? 0 : info.source_offsets.front()) << ",";
  os << "\"copies\":" << info.source_offsets.size() << ",";
  os << "\"size\":" << info.raw.size() << "}";
  return os.str();
}

}  // namespace dctool
