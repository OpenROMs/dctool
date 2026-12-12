#include "gdi_sorttxt.h"

#include <algorithm>
#include <cctype>
#include <stdexcept>

#include "common.h"
#include "gdi_extract.h"

namespace dctool {
namespace {

enum class SortKey { ExLoc, ExLen, Name };

SortKey resolve_key(const std::string& crit) {
  const std::string lowered = lower_ascii(crit);
  if (lowered == "ex_loc") return SortKey::ExLoc;
  if (lowered == "ex_len" || lowered == "size") return SortKey::ExLen;
  if (lowered == "name") return SortKey::Name;
  throw std::runtime_error("Unknown sort criterion: " + crit);
}

}  // namespace

std::string build_sorttxt_from_entries(
    const std::vector<Iso9660::TreeEntry>& entries,
    const GdiSorttxtOptions& options) {
  const SortKey key = resolve_key(options.crit);
  // gditools treats a lowercase first letter as "reverse"; the first entry in
  // the file therefore represents the last object written to the disc.
  const bool reverse =
      !options.crit.empty() &&
      std::islower(static_cast<unsigned char>(options.crit.front())) != 0;

  std::vector<const Iso9660::TreeEntry*> files;
  for (const auto& entry : entries) {
    if (!entry.record.is_dir()) files.push_back(&entry);
  }

  auto less = [key](const Iso9660::TreeEntry* a, const Iso9660::TreeEntry* b) {
    switch (key) {
      case SortKey::ExLoc: return a->record.ex_loc < b->record.ex_loc;
      case SortKey::ExLen: return a->record.ex_len < b->record.ex_len;
      case SortKey::Name: return a->path < b->path;
    }
    return false;
  };
  if (reverse) {
    std::stable_sort(files.begin(), files.end(),
                     [&](const Iso9660::TreeEntry* a, const Iso9660::TreeEntry* b) {
                       return less(b, a);
                     });
  } else {
    std::stable_sort(files.begin(), files.end(), less);
  }

  std::string sorttxt;
  const int spacer = options.spacer;
  auto append_line = [&](const std::string& filename, int importance) {
    sorttxt += options.prefix;
    sorttxt += filename;
    sorttxt += ' ';
    sorttxt += std::to_string(importance);
    sorttxt += "\r\n";
  };

  for (size_t i = 0; i < files.size(); ++i) {
    append_line(files[i]->path, spacer * static_cast<int>(i + 1));
  }
  if (!options.dummy.empty()) {
    std::string dummy = options.dummy;
    if (dummy.front() != '/') dummy = "/" + dummy;
    append_line(dummy, spacer * static_cast<int>(files.size() + 1));
  }
  return sorttxt;
}

std::string gdi_build_sorttxt(const std::string& gdi_path,
                              const GdiSorttxtOptions& options) {
  GdiDisc disc = GdiDisc::open(gdi_path);
  Iso9660 iso([&disc](uint64_t lba, uint32_t count) {
    return disc.read_sectors(lba, count);
  });
  return build_sorttxt_from_entries(iso.all_entries(), options);
}

}  // namespace dctool
