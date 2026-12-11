#include "ipbin_editor.h"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <stdexcept>

#include "common.h"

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

}  // namespace

IpbinInfo read_ipbin(const std::string& path) {
  const fs::path file = from_utf8(path);
  if (!path_exists(file)) {
    throw std::runtime_error("IP.BIN not found: " + path);
  }
  const auto data = read_file(file);
  if (data.size() < 2048) {
    throw std::runtime_error("File too small to be IP.BIN: " +
                             std::to_string(data.size()) +
                             " bytes (need 2048)");
  }
  const std::string hardware_raw(reinterpret_cast<const char*>(data.data()), 16);
  const std::string hardware = trim_right(hardware_raw);
  if (hardware.find("SEGA") == std::string::npos) {
    throw std::runtime_error("Not a valid Dreamcast IP.BIN (hardware_id: \"" +
                             hardware + "\")");
  }

  IpbinInfo info;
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
  os << "],\"size\":" << info.raw.size() << "}";
  return os.str();
}

}  // namespace dctool
