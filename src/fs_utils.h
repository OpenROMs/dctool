#pragma once

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "common.h"

namespace dctool {

inline std::string unique_suffix() {
  return std::to_string(
      std::chrono::steady_clock::now().time_since_epoch().count());
}

inline std::string lower_path(std::string value) {
  std::replace(value.begin(), value.end(), '\\', '/');
  return lower_ascii(value);
}

inline bool same_content(const fs::path& left, const fs::path& right) {
  std::error_code ec;
  if (!fs::exists(left, ec) || !fs::exists(right, ec)) return false;
  if (fs::file_size(left, ec) != fs::file_size(right, ec)) return false;
  return read_file(left) == read_file(right);
}

inline std::vector<fs::path> list_files(const fs::path& root) {
  std::vector<fs::path> files;
  std::error_code ec;
  for (const auto& item : fs::recursive_directory_iterator(root, ec)) {
    if (ec) break;
    if (item.is_regular_file()) files.push_back(item.path());
  }
  return files;
}

inline bool path_within(const fs::path& base, const fs::path& candidate) {
  const std::string base_text = fs::weakly_canonical(base).string();
  const std::string candidate_text = fs::weakly_canonical(candidate).string();
  if (candidate_text == base_text) return true;
  const std::string prefix =
      base_text + std::string(1, static_cast<char>(fs::path::preferred_separator));
  return candidate_text.rfind(prefix, 0) == 0;
}

inline bool copy_tree(const fs::path& source, const fs::path& destination) {
  std::error_code ec;
  for (const auto& item : fs::recursive_directory_iterator(source, ec)) {
    if (ec) return false;
    if (!item.is_regular_file()) continue;
    const fs::path relative = fs::relative(item.path(), source, ec);
    const fs::path target = destination / relative;
    fs::create_directories(target.parent_path(), ec);
    fs::copy_file(item.path(), target, fs::copy_options::overwrite_existing, ec);
    if (ec) return false;
  }
  return true;
}

inline bool move_tree(const fs::path& source, const fs::path& destination) {
  std::error_code ec;
  std::vector<fs::path> files;
  for (const auto& item : fs::recursive_directory_iterator(source, ec)) {
    if (ec) return false;
    if (item.is_regular_file()) files.push_back(item.path());
  }
  for (const auto& file : files) {
    const fs::path relative = fs::relative(file, source, ec);
    const fs::path target = destination / relative;
    fs::create_directories(target.parent_path(), ec);
    if (fs::exists(target, ec)) fs::remove(target, ec);
    fs::rename(file, target, ec);
    if (ec) {
      fs::copy_file(file, target, fs::copy_options::overwrite_existing, ec);
      fs::remove(file, ec);
    }
    if (ec) return false;
  }
  return true;
}

}  // namespace dctool
