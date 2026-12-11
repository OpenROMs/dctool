#pragma once

#include <string>

namespace dctool {

/// Finds helper executables such as xdelta3 without assuming they are on PATH.
/// Search order: explicit override, DCTOOL_<TOOL>, the dctool executable's
/// directory (so an .orplug can ship xdelta3 beside dctool), then PATH.
class ToolResolver {
 public:
  ToolResolver();

  std::string find(const std::string& tool) const;
  void set_override(const std::string& tool, const std::string& path);

 private:
  std::string executable_dir_;
  std::string override_tool_;
  std::string override_path_;
};

}  // namespace dctool
