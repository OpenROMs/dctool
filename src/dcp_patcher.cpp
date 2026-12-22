#include "dcp_patcher.h"

#include <algorithm>
#include <filesystem>
#include <vector>

#include "common.h"
#include "fs_utils.h"
#include "gdi_detect.h"
#include "process_runner.h"
#include "tool_resolver.h"
#include "zip.h"

namespace dctool {
namespace {

void report(const DcpProgress& progress, int percent, const std::string& phase) {
  if (progress) progress(percent, phase);
}

}  // namespace

DcpApplyResult dcp_apply(const std::string& dcp_path,
                         const std::string& disc_dir,
                         const std::string& output_dir,
                         const DcpApplyOptions& options) {
  DcpApplyResult result;
  const fs::path dcp = from_utf8(dcp_path);
  const fs::path disc = from_utf8(disc_dir);
  std::error_code ec;
  if (!fs::is_regular_file(dcp, ec)) {
    result.error = "DCP file not found: " + dcp_path;
    return result;
  }
  if (!fs::is_directory(disc, ec)) {
    result.error = "Disc directory not found: " + disc_dir;
    return result;
  }

  for (const auto& item : fs::directory_iterator(disc, ec)) {
    if (ec || !item.is_regular_file()) continue;
    if (lower_ascii(item.path().extension().string()) != ".gdi") continue;
    const GdiFormat format = detect_gdi_format(to_utf8(item.path()));
    if (format.conversion || format.legacy_redump) {
      result.error = format.reason;
      return result;
    }
  }

  const fs::path source = fs::weakly_canonical(disc);
  const fs::path requested = fs::weakly_canonical(from_utf8(output_dir));
  const std::string source_text = source.string();
  const std::string prefix =
      source_text + std::string(1, static_cast<char>(fs::path::preferred_separator));
  if (requested.string() == source_text || requested.string().rfind(prefix, 0) == 0) {
    result.error = "Output directory must be outside the source disc directory.";
    return result;
  }

  const fs::path staging =
      from_utf8(output_dir) / from_utf8(".dctool-staging-" + unique_suffix());
  fs::create_directories(staging, ec);
  if (!copy_tree(disc, staging)) {
    fs::remove_all(staging, ec);
    result.error = "Could not stage source disc.";
    return result;
  }

  auto fail = [&](const std::string& message) {
    result.error = message;
    fs::remove_all(staging, ec);
    return result;
  };

  std::vector<ZipEntry> entries;
  std::string error;
  if (!zip_list(dcp_path, entries, error)) {
    return fail(error);
  }

  std::vector<ZipEntry> xdelta_entries;
  const fs::path base = fs::weakly_canonical(staging);
  const int total = std::max<int>(1, static_cast<int>(entries.size()));
  int processed = 0;
  for (const auto& entry : entries) {
    if (!is_safe_zip_path(entry.name)) {
      return fail("Malicious archive entry detected (Path Traversal): " + entry.name);
    }
    const fs::path destination = base / from_utf8(entry.name);
    if (!path_within(base, destination)) {
      return fail("Malicious archive entry detected (Path Traversal): " + entry.name);
    }
    const std::string normalized = lower_path(entry.name);
    if (normalized == "bootsector/ip.bin") {
      const fs::path ipbin = base / "IP.BIN";
      const bool existed = fs::exists(ipbin, ec);
      const bool changed = !existed || read_file(ipbin) != entry.data;
      if (!write_file(ipbin, entry.data)) {
        return fail("Could not write IP.BIN.");
      }
      result.ipbin_replaced = changed;
      result.ipbin_preserved = !changed;
      report(options.progress, ++processed * 100 / total, "IP.BIN");
      continue;
    }
    if (normalized.rfind("xdelta/", 0) == 0) {
      if (!entry.is_dir) xdelta_entries.push_back(entry);
      report(options.progress, ++processed * 100 / total, entry.name);
      continue;
    }
    if (entry.is_dir) {
      report(options.progress, ++processed * 100 / total, entry.name);
      continue;
    }
    const bool existed = fs::exists(destination, ec);
    if (!write_file(destination, entry.data)) {
      return fail("Could not write patched file: " + entry.name);
    }
    if (existed) {
      ++result.files_overwritten;
    } else {
      ++result.files_added;
    }
    report(options.progress, ++processed * 100 / total, entry.name);
  }

  if (!xdelta_entries.empty()) {
    ToolResolver tools;
    if (!options.xdelta_path.empty()) {
      tools.set_override("xdelta3", options.xdelta_path);
    }
    const std::string xdelta = tools.find("xdelta3");
    if (xdelta.empty()) {
      return fail(
          "This DCP contains xdelta3 deltas but xdelta3 was not found. "
          "Install xdelta3, put it beside dctool, or pass --xdelta3 <path>.");
    }

    const fs::path temp_dir =
        fs::temp_directory_path(ec) / from_utf8("dctool_dcp_apply_" + unique_suffix());
    fs::create_directories(temp_dir, ec);

    for (const auto& entry : xdelta_entries) {
      std::string relative = entry.name;
      if (relative.rfind("xdelta/", 0) == 0) relative = relative.substr(7);
      else if (relative.rfind("xdelta\\", 0) == 0) relative = relative.substr(7);
      std::replace(relative.begin(), relative.end(), '\\', '/');
      if (!is_safe_zip_path(relative)) {
        fs::remove_all(temp_dir, ec);
        return fail("Malicious archive entry detected (Path Traversal): " + entry.name);
      }
      const std::string lower = lower_ascii(relative);
      for (const char* ext : {".xdelta3", ".xdelta", ".xd", ".vcdiff"}) {
        const std::string suffix(ext);
        if (lower.size() >= suffix.size() &&
            lower.compare(lower.size() - suffix.size(), suffix.size(), suffix) == 0) {
          relative = relative.substr(0, relative.size() - suffix.size());
          break;
        }
      }
      const fs::path destination = base / from_utf8(relative);
      if (!path_within(base, destination)) {
        fs::remove_all(temp_dir, ec);
        return fail("Malicious archive entry detected (Path Traversal): " + entry.name);
      }
      if (!fs::exists(destination, ec)) {
        fs::remove_all(temp_dir, ec);
        return fail("DCP targets a file missing from the source disc: " + relative);
      }

      const fs::path patch_tmp =
          temp_dir / from_utf8("patch_" + std::to_string(result.xdelta_applied) + ".xd");
      if (!write_file(patch_tmp, entry.data)) {
        fs::remove_all(temp_dir, ec);
        return fail("Could not write temporary xdelta patch.");
      }
      const fs::path patched = from_utf8(destination.string() + ".patched");
      std::vector<std::string> args = {"-d"};
      if (options.ignore_checksum) args.push_back("-n");
      args.push_back("-s");
      args.push_back(destination.string());
      args.push_back(patch_tmp.string());
      args.push_back(patched.string());
      const ProcessResult applied = run_process(xdelta, args, nullptr);
      if (applied.started && applied.exit_code == 0 && fs::exists(patched, ec)) {
        fs::rename(patched, destination, ec);
        if (!ec) {
          ++result.xdelta_applied;
          ++result.files_patched;
        }
      } else {
        std::string detail = applied.stderr_tail.empty() ? applied.error
                                                          : applied.stderr_tail;
        fs::remove_all(temp_dir, ec);
        return fail("xdelta3 failed for " + relative + ": " + detail);
      }
    }
    fs::remove_all(temp_dir, ec);
  }

  if (!move_tree(staging, from_utf8(output_dir))) {
    return fail("Could not commit patched disc.");
  }
  fs::remove_all(staging, ec);
  result.success = true;
  report(options.progress, 100, "Done");
  return result;
}

}  // namespace dctool
