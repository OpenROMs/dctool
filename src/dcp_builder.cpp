#include "dcp_builder.h"

#include <algorithm>
#include <filesystem>
#include <vector>

#include "common.h"
#include "fs_utils.h"
#include "process_runner.h"
#include "tool_resolver.h"
#include "zip.h"

namespace dctool {
namespace {

bool encode_xdelta(const std::string& binary, const fs::path& original,
                   const fs::path& modified, const fs::path& output) {
  const ProcessResult result =
      run_process(binary, {"-e", "-s", original.string(), modified.string(),
                           output.string()},
                  nullptr);
  return result.started && result.exit_code == 0 && fs::exists(output);
}

void report(const DcpProgress& progress, int percent, const std::string& phase) {
  if (progress) progress(percent, phase);
}

}  // namespace

DcpBuildResult dcp_build(const std::string& original_dir,
                         const std::string& modified_dir,
                         const std::string& output_path,
                         const DcpBuildOptions& options) {
  DcpBuildResult result;
  result.output_path = output_path;
  const fs::path original_root = from_utf8(original_dir);
  const fs::path modified_root = from_utf8(modified_dir);
  std::error_code ec;
  if (!fs::is_directory(original_root, ec)) {
    result.error = "Original disc directory not found: " + original_dir;
    return result;
  }
  if (!fs::is_directory(modified_root, ec)) {
    result.error = "Modified disc directory not found: " + modified_dir;
    return result;
  }

  ToolResolver tools;
  if (!options.xdelta_path.empty()) {
    tools.set_override("xdelta3", options.xdelta_path);
  }
  const std::string xdelta = tools.find("xdelta3");
  const bool can_xdelta = options.use_xdelta && !xdelta.empty();
  result.xdelta_used = can_xdelta;

  const fs::path temp_dir =
      fs::temp_directory_path(ec) / from_utf8("dctool_dcp_" + unique_suffix());
  fs::create_directories(temp_dir, ec);

  std::vector<ZipEntry> entries;
  const auto modified_files = list_files(modified_root);
  int patch_index = 0;
  int processed = 0;
  const int total = std::max<int>(1, static_cast<int>(modified_files.size()));

  for (const auto& modified_file : modified_files) {
    const std::string relative =
        fs::relative(modified_file, modified_root, ec).generic_string();
    const std::string normalized = lower_path(relative);

    if (normalized == "bootsector/ip.bin" || normalized == "ip.bin") {
      fs::path original_ipbin = original_root / "bootsector" / "IP.BIN";
      if (!fs::exists(original_ipbin, ec)) original_ipbin = original_root / "IP.BIN";
      if (!fs::exists(original_ipbin, ec) ||
          !same_content(original_ipbin, modified_file)) {
        ZipEntry entry;
        entry.name = "bootsector/IP.BIN";
        entry.data = read_file(modified_file);
        entries.push_back(std::move(entry));
        result.ipbin_replaced = true;
        ++result.files_added;
      } else {
        ++result.files_unchanged;
      }
      report(options.progress,
             static_cast<int>(++processed * 100 / total), "IP.BIN");
      continue;
    }
    if (normalized.rfind("bootsector/", 0) == 0) {
      report(options.progress,
             static_cast<int>(++processed * 100 / total), relative);
      continue;
    }

    const fs::path original_file = original_root / from_utf8(relative);
    if (!fs::exists(original_file, ec)) {
      ZipEntry entry;
      entry.name = relative;
      entry.data = read_file(modified_file);
      entries.push_back(std::move(entry));
      ++result.files_added;
      report(options.progress,
             static_cast<int>(++processed * 100 / total), relative);
      continue;
    }
    if (same_content(original_file, modified_file)) {
      ++result.files_unchanged;
      report(options.progress,
             static_cast<int>(++processed * 100 / total), relative);
      continue;
    }

    bool encoded = false;
    if (can_xdelta) {
      const fs::path patch_path =
          temp_dir / from_utf8("patch_" + std::to_string(patch_index++) + ".xd");
      if (encode_xdelta(xdelta, original_file, modified_file, patch_path)) {
        ZipEntry entry;
        entry.name = "xdelta/" + relative + ".xdelta";
        entry.data = read_file(patch_path);
        entries.push_back(std::move(entry));
        ++result.files_diffed;
        encoded = true;
      }
    }
    if (!encoded) {
      ZipEntry entry;
      entry.name = relative;
      entry.data = read_file(modified_file);
      entries.push_back(std::move(entry));
      ++result.files_added;
    }
    report(options.progress, static_cast<int>(++processed * 100 / total),
           relative);
  }

  std::sort(entries.begin(), entries.end(),
            [](const ZipEntry& a, const ZipEntry& b) { return a.name < b.name; });

  const fs::path output_file = from_utf8(output_path);
  if (!output_file.parent_path().empty()) {
    fs::create_directories(output_file.parent_path(), ec);
  }
  std::string error;
  report(options.progress, 95, "Writing DCP");
  if (!zip_create(output_path, entries, error)) {
    result.error = error;
    fs::remove_all(temp_dir, ec);
    return result;
  }
  fs::remove_all(temp_dir, ec);
  result.output_size = path_size(output_file);
  result.success = true;
  report(options.progress, 100, "Done");
  return result;
}

}  // namespace dctool
