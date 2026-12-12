#include "gdi_to_iso.h"

#include <fstream>
#include <stdexcept>
#include <vector>

#include "common.h"
#include "gdi_extract.h"

namespace dctool {
namespace {

constexpr uint32_t kLogicalSector = 2048;
constexpr uint32_t kRawSector = 2352;
constexpr uint32_t kRawPayloadOffset = 16;
constexpr uint64_t kChunk = 1 * 1024 * 1024;

}  // namespace

bool bin_to_iso(const std::string& bin_path, const std::string& out_iso) {
  std::ifstream in(from_utf8(bin_path), std::ios::binary);
  if (!in) throw std::runtime_error("Track file not found: " + bin_path);
  std::ofstream out(from_utf8(out_iso), std::ios::binary | std::ios::trunc);
  if (!out) throw std::runtime_error("Cannot write " + out_iso);

  std::vector<uint8_t> raw(kRawSector);
  while (true) {
    in.read(reinterpret_cast<char*>(raw.data()),
            static_cast<std::streamsize>(raw.size()));
    const auto got = static_cast<size_t>(in.gcount());
    if (got == 0) break;
    if (got > kRawPayloadOffset) {
      const size_t payload = std::min<size_t>(kLogicalSector,
                                              got - kRawPayloadOffset);
      out.write(reinterpret_cast<const char*>(raw.data() + kRawPayloadOffset),
                static_cast<std::streamsize>(payload));
    }
    if (got < raw.size()) break;
  }
  return static_cast<bool>(out);
}

bool gdi_to_iso(const std::string& gdi_path, const std::string& out_iso) {
  GdiDisc disc = GdiDisc::open(gdi_path);
  std::ofstream out(from_utf8(out_iso), std::ios::binary | std::ios::trunc);
  if (!out) throw std::runtime_error("Cannot write " + out_iso);

  const uint64_t total = disc.total_bytes();
  uint64_t offset = 0;
  while (offset < total) {
    const uint64_t length = std::min(kChunk, total - offset);
    const std::vector<uint8_t> chunk = disc.read_bytes(offset, length);
    if (chunk.empty()) break;
    out.write(reinterpret_cast<const char*>(chunk.data()),
              static_cast<std::streamsize>(chunk.size()));
    offset += chunk.size();
    if (chunk.size() < length) break;
  }
  return static_cast<bool>(out);
}

}  // namespace dctool
