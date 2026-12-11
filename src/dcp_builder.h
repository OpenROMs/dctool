#pragma once

#include <cstdint>
#include <string>

#include "dcp_types.h"

namespace dctool {

struct DcpBuildOptions {
  bool use_xdelta = true;
  std::string xdelta_path;
  DcpProgress progress;
};

struct DcpBuildResult {
  bool success = false;
  std::string output_path;
  int files_added = 0;
  int files_diffed = 0;
  int files_unchanged = 0;
  bool ipbin_replaced = false;
  bool xdelta_used = false;
  uint64_t output_size = 0;
  std::string error;
};

DcpBuildResult dcp_build(const std::string& original_dir,
                         const std::string& modified_dir,
                         const std::string& output_path,
                         const DcpBuildOptions& options = {});

}  // namespace dctool
