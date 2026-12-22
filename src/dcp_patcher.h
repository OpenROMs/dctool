#pragma once

#include <string>

#include "dcp_types.h"

namespace dctool {

struct DcpApplyOptions {
  bool ignore_checksum = false;
  std::string xdelta_path;
  DcpProgress progress;
};

struct DcpApplyResult {
  bool success = false;
  int files_patched = 0;      // files restored from an xdelta entry
  int files_overwritten = 0;  // existing files replaced by a whole-file entry
  int files_added = 0;        // new whole files created by the patch
  int xdelta_applied = 0;
  bool ipbin_replaced = false;
  bool ipbin_preserved = false;
  std::string error;
};

DcpApplyResult dcp_apply(const std::string& dcp_path,
                         const std::string& disc_dir,
                         const std::string& output_dir,
                         const DcpApplyOptions& options = {});

}  // namespace dctool
